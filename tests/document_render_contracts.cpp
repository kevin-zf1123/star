#include "retas/document.hpp"
#include "retas/layer_move.hpp"
#include "retas/operations.hpp"
#include <algorithm>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
void cell(retas::Raster& raster, int x, int y, unsigned count, int scale = 8) {
    const int source_x = x * scale, source_y = y * scale;
    auto& tile = raster.tiles[{source_x / 256, source_y / 256}];
    if (!tile)
        tile = std::make_shared<retas::Bytes>(raster.tile_bytes(), 0);
    else if (tile.use_count() != 1)
        tile = std::make_shared<retas::Bytes>(*tile);
    for (int row = 0; row < scale; ++row)
        for (int column = 0; column < scale; ++column) {
            const auto bit = std::size_t(source_y % 256 + row) * 256 + source_x % 256 + column;
            const auto mask = std::uint8_t(1u << (7 - bit % 8));
            auto& byte = tile->at(bit / 8);
            byte = std::uint8_t((byte & ~mask) | (count ? mask : 0));
            if (count)
                --count;
        }
}
retas::DocumentData draw_layer() {
    // Native sub_629640 creates one-bit DrawLine children at eight times
    // the owner DPI. The color comes from the plane's Color64 sideband.
    auto data = retas::make_document(64, 64, 1, 144);
    auto& layer = data.layers[0];
    layer.family = 0x12000200;
    layer.common.flags[2] = 1;
    auto& plane = layer.planes[0];
    plane.family = 0x11210001;
    plane.common.width = 512;
    plane.common.height = 512;
    plane.common.resolution = 1152;
    plane.common.flags[4] = 1;
    plane.common.color = 0xffff000000000000ULL;
    plane.raster = retas::Raster(512, 512, 1, 1152);
    cell(*plane.raster, 10, 8, 64);
    return data;
}
retas::DocumentData scaled_line(int scale) {
    auto data = retas::make_document(160, 160, 1, 144);
    auto& plane = *data.active_plane();
    plane.common.width = plane.common.height = 160 * scale;
    plane.common.resolution = 144 * scale;
    plane.common.flags[4] = 1;
    plane.common.color = 0;
    plane.raster = retas::Raster(160 * scale, 160 * scale, 1, 144 * scale);
    return data;
}
void same_render(const retas::DocumentData& data) {
    const auto full = data.composite();
    bool same = true;
    for (int y = 0; y < full.height; ++y)
        for (int x = 0; x < full.width; ++x)
            same &= full.pixel(x, y) == data.composite_pixel(x, y);
    check(same, "full and incremental rendering agree over the entire page");
}
retas::Bytes raw_presence_fixture() {
    // Assemble the shared writer's unoptimized [present, zero, present]
    // records directly, independently of the canonical offscreen encoder.
    retas::Writer header, extent, blocks, offscreen, specific;
    header.u16(0x100);
    header.u32(768);
    header.u32(256);
    header.u32(1);
    header.f64(144);
    header.u32(3);
    header.u8(0);
    extent.i32(0);
    extent.i32(0);
    extent.i32(768);
    extent.i32(256);
    extent.u8(0);
    for (int block = 0; block < 3; ++block) {
        retas::Bytes payload(8192, 0);
        if (block != 1)
            payload[0] = 0x80;
        blocks.u8(1);
        blocks.u32(8192);
        blocks.raw(payload);
    }
    offscreen.section(header.data);
    offscreen.section(extent.data);
    offscreen.section(blocks.data);
    specific.section(offscreen.data);
    specific.raw(retas::ascii("raster-specific-tail"));
    auto seed = retas::make_document(768, 256, 1);
    seed.layers[0].common.opacity_mode = 2;
    const auto seed_bytes = retas::encode_cel(seed);
    retas::Reader source(seed_bytes);
    retas::Writer file, layer_set, layer, plane_set, plane;
    file.raw(source.take(6));
    file.section(source.section().rest());
    file.section(source.section().rest());
    auto layers = source.section();
    layer_set.i32(layers.i32());
    layer_set.i32(layers.i32());
    layer_set.u32(layers.u32());
    auto original_layer = layers.section();
    layer.section(original_layer.section().rest());
    layer.section(original_layer.section().rest());
    auto planes = original_layer.section();
    plane_set.i32(planes.i32());
    plane_set.i32(planes.i32());
    plane_set.u32(planes.u32());
    auto original_plane = planes.section();
    plane.section(original_plane.section().rest());
    (void)original_plane.section();
    plane.section(specific.data);
    plane.raw(original_plane.rest());
    plane_set.section(plane.data);
    plane_set.raw(planes.rest());
    layer.section(plane_set.data);
    layer.raw(original_layer.rest());
    layer_set.section(layer.data);
    layer_set.raw(layers.rest());
    file.section(layer_set.data);
    file.raw(source.rest());
    return file.data;
}
void wide_composite() {
    const retas::Pixel lower_color{0x1234, 0x4567, 0x89ab, 0xa123}, upper_color{0xfedc, 0xba98, 0x7654, 0x7123};
    auto data = retas::make_document(8, 6, 64);
    auto& lower = *data.active_plane()->raster;
    lower.set_pixel(1, 1, lower_color);
    lower.set_pixel(2, 2, lower_color);
    lower.set_pixel(3, 2, lower_color);
    auto upper = retas::make_document(8, 6, 64).layers[0];
    upper.common.x = -1;
    upper.common.y = 1;
    upper.common.opacity = 80;
    upper.planes[0].common.opacity = 63;
    upper.planes[0].common.opacity_mode = 5;
    upper.planes[0].common.x = 1000;
    upper.planes[0].common.y = -1000;
    auto& source = *upper.planes[0].raster;
    source.set_pixel(3, 1, upper_color);
    source.set_pixel(0, 0, upper_color);
    source.set_pixel(4, 1, {65535, 65535, 65535, 65535});
    source.set_pixel(5, 1, {65534, 65535, 65535, 65535});
    auto hidden_plane = upper.planes[0];
    hidden_plane.common.flags[1] = 0;
    hidden_plane.raster = retas::Raster(8, 6, 64);
    hidden_plane.raster->set_pixel(6, 3, upper_color);
    upper.planes.push_back(hidden_plane);
    data.layers.push_back(upper);
    auto hidden_layer = retas::make_document(8, 6, 64).layers[0];
    hidden_layer.common.flags[1] = 0;
    hidden_layer.planes[0].raster->set_pixel(6, 4, upper_color);
    data.layers.push_back(hidden_layer);
    const auto before = retas::encode_cel(data);
    const auto wide = data.composite(64), display = data.composite();
    check(wide.depth == 64 && wide.width == 8 && wide.height == 6 && wide.resolution == data.base.dpi &&
              wide.pixel(1, 1) == lower_color,
          "64-bit composite retains source low channel bytes including alpha");
    const auto opacity = std::uint16_t(80 * 63 * 65535ull / 10000);
    check(wide.pixel(2, 2) == retas::over(lower_color, upper_color, opacity),
          "64-bit multilayer composite retains complete intermediate alpha and color through owner and plane opacity");
    check(!wide.pixel(0, 1).a && wide.pixel(3, 2) == lower_color && wide.pixel(4, 2).r == 65534 &&
              !wide.pixel(5, 4).a && !wide.pixel(6, 4).a,
          "wide rendering preserves owner offset clipping, exact-white mode5, and layer/plane visibility rules");
    check(display.depth == 32 && display.same_pixels(data.composite(32)),
          "default composite remains the explicit 32-bit wrapper");
    bool legacy_equal = true;
    for (int y = 0; y < 6; ++y)
        for (int x = 0; x < 8; ++x)
            legacy_equal &= display.pixel(x, y) == data.composite_pixel(x, y);
    check(legacy_equal && display.pixel(2, 2) != wide.pixel(2, 2),
          "default keeps established per-plane display quantization rather than narrowing wide composition at the end");
    check(retas::encode_cel(data) == before, "wide composite leaves source pixels and metadata unchanged");
    for (int depth : {-1, 0, 8, 16, 24, 48, 128}) {
        bool rejected = false;
        try {
            (void)data.composite(depth);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        check(rejected && retas::encode_cel(data) == before,
              "invalid composite depth rejects without mutating the source");
    }
    const auto line = draw_layer();
    check(line.composite(64).pixel(10, 8) == line.composite().pixel(10, 8),
          "wide output retains the existing one-bit line material conversion rather than replacing its kernel");
}
}  // namespace
int main() {
    try {
        wide_composite();
        auto data = draw_layer();
        check(data.composite_pixel(10, 8) == retas::Pixel::rgba8(0, 0, 0),
              "native eightfold DrawLine coordinates map into their owner layer");
        check(data.composite_pixel(9, 8).a == 0 && data.composite_pixel(11, 8).a == 0,
              "one complete 8x8 source block covers one document pixel");
        cell(*data.active_plane()->raster, 32, 32, 64);
        check(data.composite_pixel(32, 32) == retas::Pixel::rgba8(0, 0, 0),
              "a complete cell at both sparse tile boundaries starts at byte zero of the next tile");
        const auto targets = retas::selected_move_layers(data);
        retas::move_raster_layers(data, targets, 1, 0);
        check(data.composite_pixel(11, 8) == retas::Pixel::rgba8(0, 0, 0) && data.composite_pixel(10, 8).a == 0,
              "native eightfold layer moves by the requested document pixel after sparse expansion");
        const auto full = data.composite();
        check(full.pixel(11, 8) == data.composite_pixel(11, 8),
              "full rendering and incremental sampling share the same plane geometry");
        const auto reopened = retas::decode_cel(retas::encode_cel(data));
        check(reopened.composite_pixel(11, 8) == full.pixel(11, 8),
              "expanded DrawLine retains visible placement after native save/reopen");
        same_render(data);
        auto coverage = draw_layer();
        auto& line = *coverage.active_plane();
        auto& owner = coverage.layers[0];
        // Exact coverage values from sub_64BBA0. RGB remains straight in the
        // rebuild API; native display-cache blend rounding is a separate contract.
        for (const auto [count, alpha] :
             {std::pair{0u, 0u}, {1u, 3u}, {16u, 63u}, {32u, 127u}, {63u, 251u}, {64u, 255u}}) {
            cell(*line.raster, 10, 8, count);
            check(coverage.composite_pixel(10, 8).a == alpha * 257, "8x8 coverage truncates before owner opacity");
        }
        owner.common.opacity = 50;
        line.common.opacity = 0;
        check(coverage.composite_pixel(10, 8) == retas::Pixel::rgba8(0, 0, 0, 127),
              "DrawLine opacity uses owner percent and native half-tie conversion without multiplying plane opacity");
        cell(*line.raster, 10, 8, 32);
        check(coverage.composite_pixel(10, 8) == retas::Pixel::rgba8(0, 0, 0, 63),
              "owner opacity scales already quantized eightfold coverage");
        owner.common.opacity = 100;
        line.common.color = 0x1234fe0080000100ULL;
        cell(*line.raster, 10, 8, 64);
        check(coverage.composite_pixel(10, 8) == retas::Pixel::rgba8(1, 128, 254),
              "sideband RGB takes high bytes in native Color64 order and ignores sideband alpha");
        line.common.flags[4] = 0;
        check(coverage.composite_pixel(10, 8) == retas::Pixel::rgba8(0, 0, 0), "absent sideband selects black");
        line.raster->color_order = 9;
        const auto unusual_order = retas::decode_cel(retas::encode_cel(coverage));
        check(unusual_order.active_plane()->raster->color_order == 9 &&
                  unusual_order.composite_pixel(10, 8) == retas::Pixel::rgba8(0, 0, 0),
              "retained low-depth color-order metadata does not change one-bit packing or trigger unscaled fallback");
        line.common.x = std::numeric_limits<int>::max();
        line.common.y = std::numeric_limits<int>::min();
        owner.common.resolution = 72;
        check(coverage.composite_pixel(10, 8) == retas::Pixel::rgba8(0, 0, 0),
              "eightfold display uses document DPI and only owner origin, ignoring stored plane origin and owner DPI");
        line.common.flags[1] = 0;
        check(!coverage.composite_pixel(10, 8).a, "plane visibility gates eightfold render");
        line.common.flags[1] = 1;
        owner.common.flags[1] = 0;
        check(!coverage.composite_pixel(10, 8).a, "owner visibility gates eightfold render");
        owner.common.flags[1] = 1;
        owner.common.x = -10;
        owner.common.y = -8;
        check(coverage.composite_pixel(0, 0) == retas::Pixel::rgba8(0, 0, 0),
              "negative owner origin clips in document coordinates");
        same_render(coverage);
        owner.common.x = std::numeric_limits<int>::min();
        same_render(coverage);
        check(!coverage.composite_pixel(0, 0).a, "extreme owner origin cannot wrap into the page");
        auto edges = draw_layer();
        auto& edge_plane = *edges.active_plane();
        edge_plane.common.width = edge_plane.raster->width = 263;
        edge_plane.common.height = edge_plane.raster->height = 263;
        cell(*edge_plane.raster, 31, 31, 64);
        cell(*edge_plane.raster, 32, 31, 64);
        cell(*edge_plane.raster, 31, 32, 64);
        const auto payloads = edge_plane.raster->tiles;
        const auto raw = retas::encode_cel(edges);
        check(edges.composite_pixel(31, 31).a == 65535 && !edges.composite_pixel(32, 31).a &&
                  !edges.composite_pixel(31, 32).a,
              "incomplete logical cells are excluded even when edge backing contains bits");
        same_render(edges);
        check(edge_plane.raster->tiles == payloads && retas::encode_cel(edges) == raw,
              "rendering preserves source bytes and sparse backing identities");
        auto mixed = retas::make_document(64, 64);
        mixed.layers[0].common.flags[2] = 1;
        mixed.active_plane()->raster->set_pixel(10, 8, retas::Pixel::rgba8(0, 0, 255));
        mixed.layers[0].planes.push_back(draw_layer().layers[0].planes[0]);
        cell(*mixed.layers[0].planes[1].raster, 10, 8, 32);
        check(mixed.composite_pixel(10, 8) == retas::Pixel::rgba8(0, 0, 128),
              "a high-DPI child independently samples above a document-DPI raster in the same layer");
        same_render(mixed);
        retas::move_raster_layers(mixed, retas::selected_move_layers(mixed), 1, 0);
        // The core's last-child correction puts the owner at -31; the eightfold
        // child gains 256 source pixels, so its document sample stays at 10+1.
        // This assertion does not establish native mixed-DPI composite parity.
        check(mixed.composite_pixel(11, 8) == retas::Pixel::rgba8(0, 0, 0, 127),
              "mixed-DPI eightfold child keeps its native placement after last-child origin compensation");
        same_render(mixed);
        for (const int scale : {2, 4}) {
            auto sampled = scaled_line(scale);
            auto& plane = *sampled.active_plane();
            auto& layer = sampled.layers[0];
            // Literal tables from sub_64B310/sub_64B740; adjacent samples exercise
            // every 2-bit/nibble phase within a byte without modifying neighbours.
            const std::array<unsigned, 5> two{0, 63, 127, 191, 255};
            const std::array<unsigned, 17> four{0,   15,  31,  47,  63,  79,  95,  111, 127,
                                                143, 159, 175, 191, 207, 223, 239, 255};
            for (int count = 0; count <= scale * scale; ++count) {
                cell(*plane.raster, 16 + count, 8, unsigned(count), scale);
                check(sampled.composite_pixel(16 + count, 8).a == (scale == 2 ? two[count] : four[count]) * 257,
                      "2x/4x one-bit coverage follows native per-cell integer tables");
            }
            const int next_tile = 256 / scale;
            cell(*plane.raster, next_tile, next_tile, unsigned(scale * scale), scale);
            check(sampled.composite_pixel(next_tile, next_tile) == retas::Pixel::rgba8(0, 0, 0) &&
                      !sampled.composite_pixel(next_tile - 1, next_tile).a &&
                      !sampled.composite_pixel(next_tile, next_tile - 1).a,
                  "2x/4x cells align at both 256-pixel source tile boundaries");
            same_render(sampled);
            layer.common.opacity = 25;
            plane.common.opacity = 0;
            plane.common.color = 0x8000fe0080000100ULL;
            cell(*plane.raster, 10, 10, unsigned(scale * scale), scale);
            check(sampled.composite_pixel(10, 10) == retas::Pixel::rgba8(1, 128, 254, 192),
                  "2x/4x material alpha uses bitwise OR of owner 0x40 and sideband 0x80");
            plane.common.color |= 0xffff000000000000ULL;
            check(sampled.composite_pixel(10, 10) == retas::Pixel::rgba8(1, 128, 254),
                  "opaque sideband alpha takes precedence over low owner opacity in 2x/4x wrappers");
            plane.common.flags[4] = 0;
            check(sampled.composite_pixel(10, 10) == retas::Pixel::rgba8(0, 0, 0, 64),
                  "disabled sideband removes its RGB and alpha contribution");
            plane.common.x = std::numeric_limits<int>::max();
            plane.common.y = std::numeric_limits<int>::min();
            layer.common.resolution = 72;
            layer.common.x = -10;
            layer.common.y = -10;
            check(sampled.composite_pixel(0, 0) == retas::Pixel::rgba8(0, 0, 0, 64),
                  "2x/4x display uses document DPI and owner origin independently of stored plane origin");
            same_render(sampled);
            const auto encoded = retas::encode_cel(sampled);
            const auto roundtrip = retas::decode_cel(encoded);
            check(roundtrip.composite().same_pixels(sampled.composite()),
                  "2x/4x material, DPI and sparse pixels retain their display after CEL reopen");
        }
        for (const int width : {257, 259}) {
            auto odd = scaled_line(2);
            auto& plane = *odd.active_plane();
            plane.common.width = plane.raster->width = width;
            plane.common.height = plane.raster->height = 259;
            // Only the logically out-of-range right bit is set, in both rows.
            // Source-provider clipping retains this backing byte for sub_64B310.
            const auto last = width / 2;
            cell(*plane.raster, last, 10, 0, 2);
            auto& bytes = *plane.raster->tiles.at({width / 256, 0});
            for (const int y : {20, 21})
                bytes.at(std::size_t(y) * 32 + (width % 256) / 8) |= std::uint8_t(1u << (7 - width % 8));
            cell(*plane.raster, 10, 129, 4, 2);
            check(odd.composite_pixel(last, 10) == retas::Pixel::rgba8(0, 0, 0, 127),
                  "2x odd-right pair includes the preserved bit beyond logical width");
            check(!odd.composite_pixel(10, 129).a, "2x odd-bottom row is excluded even with nonzero backing");
            same_render(odd);
            const auto encoded = retas::encode_cel(odd);
            const auto roundtrip = retas::decode_cel(encoded);
            check(
                !roundtrip.composite_pixel(last, 10).a &&
                    !roundtrip.active_plane()->raster->tiles.contains({width / 256, 0}) &&
                    retas::encode_cel(roundtrip, retas::SavePolicy::ExactRaw, true) == encoded,
                "native canonical save drops a tile with only out-of-range bits, while ExactRaw preserves the loaded archive");
            plane.raster->tiles.erase({width / 256, 0});
            check(!odd.composite_pixel(last, 10).a, "an absent rightmost tile contributes no synthetic tail pixels");
        }
        auto quarter_edge = scaled_line(4);
        auto& quarter = *quarter_edge.active_plane();
        quarter.common.width = quarter.raster->width = 259;
        quarter.common.height = quarter.raster->height = 259;
        cell(*quarter.raster, 63, 63, 16, 4);
        cell(*quarter.raster, 64, 63, 16, 4);
        cell(*quarter.raster, 63, 64, 16, 4);
        check(quarter_edge.composite_pixel(63, 63).a == 65535 && !quarter_edge.composite_pixel(64, 63).a &&
                  !quarter_edge.composite_pixel(63, 64).a,
              "4x sampling truncates incomplete cells on both right and bottom edges");
        same_render(quarter_edge);
        auto ordinary = retas::make_document(16, 16);
        auto& ordinary_owner = ordinary.layers[0];
        auto& ordinary_plane = *ordinary.active_plane();
        ordinary_owner.common.x = 3;
        ordinary_owner.common.y = 2;
        ordinary_plane.common.x = std::numeric_limits<int>::max();
        ordinary_plane.common.y = std::numeric_limits<int>::min();
        ordinary_plane.raster->set_pixel(2, 4, retas::Pixel::rgba8(12, 34, 56));
        check(ordinary.composite_pixel(5, 6) == retas::Pixel::rgba8(12, 34, 56),
              "ordinary raster display uses only owner origin despite extreme stored plane coordinates");
        same_render(ordinary);
        const auto local = retas::raster_local_rect(ordinary_owner, *ordinary_plane.raster, {5, 6, 1, 1});
        check(local.x == 2 && local.y == 4 && local.width == 1 && local.height == 1,
              "document selection and ordinary display share owner-local geometry");
        ordinary_owner.common.x = std::numeric_limits<int>::min();
        ordinary_owner.common.y = std::numeric_limits<int>::max();
        const auto outside =
            retas::raster_local_rect(ordinary_owner, *ordinary_plane.raster,
                                     {std::numeric_limits<int>::max(), std::numeric_limits<int>::min(), 1, 1});
        check(outside.width == 0 && outside.height == 0,
              "extreme document selection clips in int64 before narrowing to local coordinates");
        auto unit = retas::make_document(270, 270, 1, 144);
        auto& unit_owner = unit.layers[0];
        auto& unit_plane = *unit.active_plane();
        unit_plane.common.flags[4] = 1;
        unit_plane.common.color = 0x8000fe5680340112ULL;
        // sub_63C4A0 + sub_64AFD0: set bits use Color64 RGB and replace its
        // alpha with rtMulDiv(255, owner opacity, 100); plane opacity is unused.
        for (int bit = 0; bit < 8; ++bit)
            cell(*unit_plane.raster, 16 + bit, 8, 1, 1);
        cell(*unit_plane.raster, 256, 256, 1, 1);
        check(unit.composite_pixel(16, 8) == retas::Pixel::rgba8(1, 128, 254),
              "1x one-bit material takes Color64 high-byte RGB instead of coverage-only black");
        for (const auto [opacity, alpha] : {std::pair{0, 0}, {1, 3}, {25, 64}, {50, 127}, {75, 191}, {100, 255}}) {
            unit_owner.common.opacity = opacity;
            unit_plane.common.opacity = 0;
            check(unit.composite_pixel(16, 8).a == alpha * 257,
                  "1x material replaces sideband alpha with native owner opacity and ignores plane opacity");
        }
        unit_owner.common.opacity = 25;
        bool phases = true;
        for (int bit = 0; bit < 8; ++bit)
            phases &= unit.composite_pixel(16 + bit, 8) == retas::Pixel::rgba8(1, 128, 254, 64);
        check(phases && !unit.composite_pixel(15, 8).a && !unit.composite_pixel(24, 8).a,
              "1x reads all eight MSB-first bit phases and leaves clear bits transparent");
        check(unit.composite_pixel(256, 256) == retas::Pixel::rgba8(1, 128, 254, 64) && !unit.composite_pixel(256, 0).a,
              "1x addresses independent sparse tile rows and absent blocks");
        unit_plane.common.color = 0xffffffffffffffffULL;
        unit_plane.common.opacity_mode = 5;
        check(unit.composite_pixel(16, 8) == retas::Pixel::rgba8(255, 255, 255, 64),
              "plane mode 5 does not white-key a 1x depth-1 material");
        unit_owner.common.opacity_mode = 2;
        unit_owner.common.opacity = 0;
        check(unit.composite_pixel(16, 8) == retas::Pixel::rgba8(255, 255, 255),
              "1x owner mode 2 forces full opacity for materialized source set bits");
        unit_owner.common.opacity_mode = 1;
        unit_owner.common.opacity = 50;
        unit_plane.common.flags[4] = 0;
        check(unit.composite_pixel(16, 8) == retas::Pixel::rgba8(0, 0, 0, 127),
              "disabled 1x sideband selects black while retaining owner alpha");
        unit_plane.raster->color_order = 9;
        unit_plane.raster->resolution = 72;
        unit_owner.common.resolution = 288;
        unit_owner.common.x = -16;
        unit_owner.common.y = -8;
        unit_plane.common.x = std::numeric_limits<int>::max();
        unit_plane.common.y = std::numeric_limits<int>::min();
        check(unit.composite_pixel(0, 0) == retas::Pixel::rgba8(0, 0, 0, 127),
              "1x dispatch compares plane Common DPI with document DPI and uses only owner origin");
        same_render(unit);
        unit_plane.raster->resolution = unit_plane.common.resolution;
        const auto unit_bytes = retas::encode_cel(unit);
        const auto unit_tiles = unit_plane.raster->tiles;
        const auto unit_reopened = retas::decode_cel(unit_bytes);
        check(unit_reopened.composite().same_pixels(unit.composite()) &&
                  retas::encode_cel(unit_reopened) == unit_bytes && unit_plane.raster->tiles == unit_tiles,
              "1x material rendering survives CEL reopen and leaves sparse backing unchanged");
        unit_plane.common.flags[1] = 0;
        check(!unit.composite_pixel(0, 0).a, "1x material honors plane visibility");
        unit_plane.common.flags[1] = 1;
        unit_owner.common.flags[1] = 0;
        check(!unit.composite_pixel(0, 0).a, "1x material honors owner visibility");
        unit_owner.common.flags[1] = 1;
        unit_owner.common.x = unit_owner.common.y = 0;
        unit_plane.common.width = unit_plane.raster->width = 259;
        unit_plane.common.height = unit_plane.raster->height = 259;
        cell(*unit_plane.raster, 258, 258, 1, 1);
        cell(*unit_plane.raster, 259, 258, 1, 1);
        cell(*unit_plane.raster, 258, 259, 1, 1);
        check(unit.composite_pixel(258, 258).a == 127 * 257 && !unit.composite_pixel(259, 258).a &&
                  !unit.composite_pixel(258, 259).a,
              "1x clips each logical bit at right and bottom edges without rendering latent backing");
        same_render(unit);
        auto gaps = retas::make_document(300, 280, 1);
        auto& gap_owner = gaps.layers[0];
        auto& gap_plane = *gaps.active_plane();
        gap_owner.common.opacity_mode = 2;
        gap_owner.common.opacity = 0;
        gap_owner.common.x = -5;
        gap_owner.common.y = 2;
        gap_plane.common.opacity = 0;
        gap_plane.common.opacity_mode = 5;
        gap_plane.common.flags[4] = 1;
        gap_plane.common.color = 0;
        gap_plane.common.width = 270;
        gap_plane.common.height = 265;
        gap_plane.raster = retas::Raster(270, 265, 1);
        cell(*gap_plane.raster, 10, 3, 1, 1);
        check(gaps.composite_pixel(251, 2) == retas::Pixel::rgba8(255, 255, 255),
              "1x owner mode 2 supplies opaque white for a missing source block independently of material and opacity");
        check(gaps.composite_pixel(5, 5) == retas::Pixel::rgba8(0, 0, 0) && !gaps.composite_pixel(6, 5).a,
              "1x owner mode 2 still distinguishes set and clear bits inside a present source block");
        check(gaps.composite_pixel(264, 266) == retas::Pixel::rgba8(255, 255, 255) &&
                  !gaps.composite_pixel(265, 266).a && !gaps.composite_pixel(264, 267).a &&
                  !gaps.composite_pixel(251, 1).a,
              "missing-block white is clipped to logical source bounds and the translated document page");
        same_render(gaps);
        gap_owner.common.opacity_mode = 1;
        check(!gaps.composite_pixel(251, 2).a, "ordinary owner mode does not synthesize missing-block white");
        gap_owner.common.opacity_mode = 2;
        auto gap_stack = gaps;
        auto lower = retas::make_document(300, 280).layers[0];
        lower.planes[0].raster->set_pixel(251, 2, retas::Pixel::rgba8(0, 0, 255));
        lower.planes[0].raster->set_pixel(6, 5, retas::Pixel::rgba8(0, 0, 255));
        gap_stack.layers.insert(gap_stack.layers.begin(), std::move(lower));
        auto upper = retas::make_document(300, 280).layers[0];
        upper.planes[0].raster->set_pixel(251, 2, retas::Pixel::rgba8(255, 0, 0, 127));
        gap_stack.layers.push_back(std::move(upper));
        check(
            gap_stack.composite_pixel(251, 2) == retas::Pixel::rgba8(255, 128, 128) &&
                gap_stack.composite_pixel(6, 5) == retas::Pixel::rgba8(0, 0, 255),
            "missing-block white occludes lower content and stays behind higher translucent content; present clear bits remain holes");
        same_render(gap_stack);
        cell(*gap_plane.raster, 256, 0, 0, 1);
        check(
            !gaps.composite_pixel(251, 2).a && gaps.composite_pixel(251, 258) == retas::Pixel::rgba8(255, 255, 255),
            "materializing an all-zero source block removes its synthetic white without affecting a neighbouring missing block");
        same_render(gaps);
        const auto gaps_bytes = retas::encode_cel(gaps);
        auto gaps_reopened = retas::decode_cel(gaps_bytes);
        check(
            gaps_reopened.composite_pixel(251, 2) == retas::Pixel::rgba8(255, 255, 255) &&
                gaps_reopened.composite_pixel(251, 258) == retas::Pixel::rgba8(255, 255, 255) &&
                !gaps_reopened.active_plane()->raster->tiles.contains({1, 0}) &&
                !gaps_reopened.active_plane()->raster->tiles.contains({1, 1}),
            "canonical CEL plane saving optimizes a present-zero block into missing-block white, as the native save wrapper does");
        gaps_reopened.active_plane()->pixels_changed = true;
        const auto optimized_bytes = retas::encode_cel(gaps_reopened);
        check(
            retas::decode_cel(optimized_bytes).composite().same_pixels(gaps_reopened.composite()) &&
                !gaps.composite_pixel(251, 2).a,
            "re-encoding the optimized plane preserves its reopened display while pure serialization leaves the caller's live raster unchanged");
        gap_owner.common.x = std::numeric_limits<int>::min();
        same_render(gaps);
        check(!gaps.composite_pixel(0, 2).a,
              "mode 2 missing-block enumeration cannot wrap an extreme negative owner origin");
        for (const int scale : {2, 4, 8}) {
            auto reduced = scaled_line(scale);
            reduced.layers[0].common.opacity_mode = 2;
            reduced.layers[0].common.opacity = 25;
            reduced.active_plane()->common.flags[4] = 0;
            cell(*reduced.active_plane()->raster, 10, 10, unsigned(scale * scale), scale);
            check(reduced.composite_pixel(10, 10) == retas::Pixel::rgba8(0, 0, 0, 64) &&
                      !reduced.composite_pixel(150, 150).a,
                  "1x owner mode 2 full-alpha and missing-white rules do not leak into 2x/4x/8x dispatch");
        }
        for (int tail = 1; tail <= 8; ++tail) {
            retas::Raster edge(256 + tail, 257, 1);
            cell(edge, 255 + tail, 256, 1, 1);
            cell(edge, 256 + tail, 256, 1, 1);
            cell(edge, 256, 257, 1, 1);
            const auto backing = *edge.tiles.at({1, 1});
            auto optimized = edge;
            optimized.prune_empty();
            check(
                optimized.tiles.contains({1, 1}) && *optimized.tiles.at({1, 1}) == backing,
                "a set logical edge bit retains the entire one-bit backing, including neighbouring right/bottom padding");
            cell(edge, 255 + tail, 256, 0, 1);
            const auto packed = retas::encode_offscreen(edge);
            retas::Reader input(packed);
            const auto decoded = retas::decode_offscreen(input);
            check(
                decoded.tiles.empty() && edge.tiles.contains({1, 1}),
                "native canonical optimization ignores padding after every possible last-byte bit phase and leaves the source object unchanged");
        }
        const auto raw_presence = raw_presence_fixture();
        auto loaded_presence = retas::decode_cel(raw_presence);
        check(!loaded_presence.active_plane()->pixels_changed &&
                  loaded_presence.active_plane()->raster->tiles.size() == 3 &&
                  !loaded_presence.composite_pixel(256, 0).a,
              "raw fixture decodes an unedited present-zero hole between two live blocks");
        const auto normalized_presence = retas::decode_cel(retas::encode_cel(loaded_presence));
        check(
            normalized_presence.active_plane()->raster->tiles.size() == 2 &&
                !normalized_presence.active_plane()->raster->tiles.contains({1, 0}) &&
                normalized_presence.composite_pixel(256, 0) == retas::Pixel::rgba8(255, 255, 255),
            "canonical plane saving optimizes unedited decoded presence, yielding native [present, absent, present] records");
        retas::Reader specific(normalized_presence.active_plane()->specific);
        (void)specific.section();
        check(specific.rest() == retas::ascii("raster-specific-tail"),
              "topology normalization retains opaque family bytes after the offscreen section");
        check(retas::encode_cel(loaded_presence, retas::SavePolicy::ExactRaw, true) == raw_presence &&
                  loaded_presence.active_plane()->raster->tiles.size() == 3 &&
                  !loaded_presence.composite_pixel(256, 0).a,
              "ExactRaw replays the unoptimized source and canonical serialization does not mutate its live topology");
        std::cout << checks << " document render checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
