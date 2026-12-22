#include "retas/light_table.hpp"
#include "retas/numeric.hpp"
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
template <class F> void rejects(F action, const char* message) {
    bool caught{};
    try {
        action();
    } catch (const std::exception&) {
        caught = true;
    }
    check(caught, message);
}
std::shared_ptr<retas::Raster> source() {
    auto result = std::make_shared<retas::Raster>(3, 2);
    result->set_pixel(0, 0, retas::Pixel::rgba8(255, 0, 0));
    result->set_pixel(1, 0, retas::Pixel::rgba8(0, 255, 0));
    result->set_pixel(2, 0, retas::Pixel::rgba8(0, 0, 255));
    result->set_pixel(0, 1, retas::Pixel::rgba8(17, 93, 201, 128));
    return result;
}
retas::LightTableScene scene(retas::LightTableRow row) {
    return retas::LightTableScene(std::span(&row, 1));
}
void placement() {
    retas::LightTableRow row;
    row.source = source();
    row.source_to_document = {2, 0, 0, 2, 4, 3};
    auto enlarged = scene(row);
    check(enlarged.row_bounds(0) == retas::Rect{4, 3, 6, 4}, "scale locates native AABB");
    auto image = enlarged.render({0, 0, 12, 10});
    check(image.pixel(4, 3) == retas::PreviewPixel{255, 0, 0, 255} &&
              image.pixel(5, 3) == retas::PreviewPixel{0, 255, 0, 255},
          "enlargement reads consecutive original cache pixels");
    check(image.pixel(7, 3) == retas::PreviewPixel{} && image.pixel(4, 5) == retas::PreviewPixel{},
          "enlargement leaves area beyond original source dimensions clear");
    row.source_to_document = {0.5, 0, 0, 0.5, 0, 0};
    const auto shrunk = scene(row);
    check(shrunk.row_bounds(0) == retas::Rect{0, 0, 1, 1}, "native exact half rounds toward zero rather than outward");
    check(shrunk.render({0, 0, 3, 2}).pixel(0, 0) == retas::PreviewPixel{255, 0, 0, 255} &&
              !shrunk.render({0, 0, 3, 2}).pixel(1, 0).a,
          "shrinking clips raw source instead of resampling");
    row.source_to_document = {-1, 0, 0, 1, 3, 0};
    const auto mirrored = scene(row).render({0, 0, 3, 2});
    check(mirrored.pixel(0, 0) == retas::PreviewPixel{255, 0, 0, 255} &&
              mirrored.pixel(2, 0) == retas::PreviewPixel{0, 0, 255, 255},
          "mirror changes bounds without reversing cache reads");
    row.source_to_document = retas::light_table_matrix({0, 0}, {0, 0}, {}, 100, 90);
    auto rotated = scene(row);
    check(rotated.row_bounds(0) == retas::Rect{-2, 0, 2, 3}, "rotation transforms four corners before integer bounds");
    image = rotated.render({-3, -1, 7, 5});
    check(image.pixel(-2, 0) == retas::PreviewPixel{255, 0, 0, 255} &&
              image.pixel(-1, 0) == retas::PreviewPixel{0, 255, 0, 255},
          "rotation retains original horizontal source ordering");
    const auto damage = rotated.render({-2, 0, 1, 2});
    for (int y = 0; y < 2; ++y)
        check(damage.pixel(-2, y) == image.pixel(-2, y), "damage samples match full render at negative placement");
    row.source_to_document = {1, 0, 0, 1, -0.9999, 0};
    check(scene(row).row_bounds(0).x == 1, "bounds retain legacy negative near-integer conversion");
    row.source_to_document = retas::light_table_matrix({0, 0}, {0, 0}, {}, 29, 365);
    check(row.source_to_document[0] > 0.28 && row.source_to_document[0] < 0.29,
          "integer29 percent and once-normalized large angle remain readable");
    check(retas::light_table_matrix({0, 0}, {0, 0}, {}, 57, -365)[0] > 0.56,
          "negative large angle retains valid transform");
    row.source_to_document = {1, 0, 0, 1, 9997, 9998};
    const auto sparse = scene(row).render_sparse({0, 0, 10000, 10000});
    check(sparse.size() == 1 && sparse.front().pixel(9997, 9998).a == 255,
          "fit-size100M page request retains sparse reference coverage");
}
void lifetime_and_rows() {
    auto raster = source();
    retas::LightTableRow row;
    row.id = 7;
    row.source = raster;
    auto original = scene(row);
    const auto bytes = retas::encode_offscreen(*raster);
    raster->set_pixel(0, 0, retas::Pixel::rgba8(0, 0, 0));
    check(original.render({0, 0, 1, 1}).pixel(0, 0) == retas::PreviewPixel{255, 0, 0, 255},
          "prepared source retains COW snapshot");
    retas::LightTableScene updated(std::span(&row, 1), &original);
    check(updated.render({0, 0, 1, 1}).pixel(0, 0) == retas::PreviewPixel{0, 0, 0, 255},
          "same source pointer with changed tile backing invalidates preparation");
    row.source_to_document[4] = 5;
    retas::LightTableScene moved(std::span(&row, 1), &updated);
    check(moved.row_bounds(0).x == 5 && moved.render({0, 0, 6, 1}).pixel(5, 0) == retas::PreviewPixel{0, 0, 0, 255},
          "placement updates while reusing prepared source");
    row.source = source();
    row.source_to_document = {1, 0, 0, 1, 0, 0};
    row.options.effective_opacity_percent = 50;
    auto blue = std::make_shared<retas::Raster>(1, 1);
    blue->set_pixel(0, 0, retas::Pixel::rgba8(0, 0, 255));
    retas::LightTableRow back = row;
    back.source = blue;
    back.id = 9;
    back.options.effective_opacity_percent = 100;
    const std::array rows{row, back};
    retas::LightTableScene stacked(rows);
    const auto cache = stacked.render({0, 0, 3, 2});
    check(cache.pixel(0, 0) == retas::PreviewPixel{127, 0, 128, 255},
          "row zero is frontmost and row alpha uses separate 256 scale");
    const auto raw = stacked.render_rows(retas::Raster(3, 2), {0, 0, 3, 2});
    check(raw.pixel(0, 0) == retas::Pixel::rgba8(127, 0, 128), "typed32 row target matches byte preview cache");
    const auto composed = retas::light_table_cache_behind(retas::Raster(3, 2), raw, {0, 0, 3, 2});
    check(composed.pixel(0, 0) == raw.pixel(0, 0), "set cache merges behind content without alpha twice");
    check(retas::encode_offscreen(*row.source) == bytes, "rendering does not mutate source storage or archive");
}
void word_profiles() {
    const retas::PreviewPixel sample{201, 93, 17, 128};
    const retas::Pixel before{50000, 40000, 60000, 12345};
    retas::PreviewReferenceOptions options;
    options.effective_opacity_percent = 50;
    check(retas::light_table_reference_behind64(before, sample, options) == retas::Pixel{47144, 31534, 47587, 25643},
          "word row literal retains byte-to-word shifts");
    options.see_through = false;
    check(retas::light_table_reference_behind64(before, sample, options) == retas::Pixel{64671, 62943, 61727, 65535},
          "word color mode squares opacity using divisor255");
    options.effective_opacity_percent = 100;
    check(retas::light_table_reference_behind64({65535, 65279, 65535, 0}, {0, 0, 0, 128}, options) ==
              retas::Pixel{48960, 48960, 48960, 65535},
          "word non-SeeThrough literal distinguishes square divisor");
    check(retas::light_table_reference_behind64({}, sample, options) == retas::Pixel{},
          "word destination green-high gate skips transparent white");
    options.see_through = true;
    options.effective_opacity_percent = 50;
    options.monotone_color = retas::Pixel::rgba8(20, 100, 240);
    options.mode = retas::PreviewReferenceMode::Monotone;
    check(retas::light_table_reference_behind64(before, sample, options) == retas::Pixel{41846, 34599, 59429, 25643},
          "word monotone uses original source luminance and signed floor");
    options.mode = retas::PreviewReferenceMode::Halftone;
    check(retas::light_table_reference_behind64(before, sample, options) == retas::Pixel{42417, 31690, 53352, 25643},
          "word halftone rounds each operand before adding");
    auto row = retas::LightTableRow{};
    auto raster = std::make_shared<retas::Raster>(1, 1);
    raster->set_pixel(0, 0, retas::Pixel::rgba8(201, 93, 17, 128));
    row.source = raster;
    row.options.effective_opacity_percent = 50;
    retas::Raster target_row(1, 1, 64);
    target_row.set_pixel(0, 0, before);
    check(scene(row).render_rows(target_row, {0, 0, 1, 1}).pixel(0, 0) == retas::Pixel{47144, 31534, 47587, 25643},
          "word internal row kernel is reachable through typed raster target");
    retas::Raster cache(2, 2, 64), target(2, 2, 64);
    cache.set_pixel(0, 0, {30000, 20000, 10000, 1});
    auto result = retas::light_table_cache_behind(target, cache, {0, 0, 2, 2});
    check(result.pixel(0, 0) == cache.pixel(0, 0), "word cache RGB already contains alpha even when alpha is one");
    target.set_pixel(0, 0, {30000, 40000, 50000, 12345});
    cache.set_pixel(0, 0, {30000, 20000, 10000, 65535});
    result = retas::light_table_cache_behind(target, cache, {0, 0, 2, 2});
    check(result.pixel(0, 0) == retas::Pixel{1159, 3043, 4927, 65535}, "word cache integer literal");
    retas::Raster bytes(2, 2);
    bytes.set_pixel(0, 0, retas::Pixel::rgba8(30, 20, 10));
    bytes.set_pixel(1, 0, retas::Pixel::rgba8(60, 50, 40, 128));
    const retas::Raster empty(2, 2, 64);
    result = retas::light_table_cache_behind(empty, bytes, {0, 0, 2, 1});
    check(result.pixel(0, 0) == retas::Pixel{12840, 65535, 65535, 32768} && result.pixel(1, 0) == retas::Pixel{},
          "source32-target64 retains four-byte footprint rather than word blending");
    check(empty.tiles.empty(), "mixed-depth candidate preserves target input");
    bytes.set_pixel(0, 1, retas::Pixel::rgba8(3, 2, 1));
    result = retas::light_table_cache_behind(empty, bytes, {0, 0, 2, 2});
    check(result.pixel(0, 1) == retas::Pixel{},
          "mixed-depth row walks source1024 stride instead of destination2048 stride");
    check(result.tiles.at({0, 0})->at(1024 + 3) == 255, "mixed-depth row footprint reaches physical half-row");
    retas::Raster wide(256, 256, 64), small(256, 256);
    wide.set_pixel(0, 255, {0, 0, 0, 65535});
    rejects([&] { retas::light_table_cache_behind(small, wide, {0, 255, 256, 1}); },
            "unsafe source64-target32 physical span is rejected");
    check(small.tiles.empty(), "unsafe mixed-depth rejection leaves target unchanged");
    retas::Raster missing(2, 2);
    check(retas::light_table_cache_behind(empty, missing, {0, 0, 2, 2}).tiles.empty(),
          "missing cache block skips target allocation");
    missing.set_pixel(0, 0, {});
    check(retas::light_table_cache_behind(empty, missing, {0, 0, 2, 2}).tiles.size() == 1,
          "present transparent cache allocates target before alpha checks");
}
void admission() {
    retas::LightTableRow row;
    row.source = source();
    auto valid = scene(row);
    row.source_to_document[0] = std::numeric_limits<double>::infinity();
    rejects([&] { scene(row); }, "nonfinite matrix rejected");
    row.source_to_document = {1, 0, 0, 1, 1e20, 0};
    rejects([&] { scene(row); }, "unrepresentable bounds rejected");
    row.source_to_document = {1, 0, 0, 1, 0, 0};
    row.options.effective_opacity_percent = 101;
    rejects([&] { scene(row); }, "invalid row opacity rejected");
    row.options = {};
    auto malformed = source();
    malformed->tiles.at({0, 0})->resize(1);
    row.source = malformed;
    rejects([&] { retas::LightTableScene next(std::span(&row, 1), &valid); },
            "malformed source is rejected before cache reuse");
    check(valid.render({0, 0, 1, 1}).pixel(0, 0).a == 255, "failed candidate leaves prior scene usable");
    rejects([&] { valid.render({0, 0, INT32_MAX, INT32_MAX}); },
            "unrepresentable area rejected before dense allocation");
    auto high = std::make_shared<retas::Raster>(1, 1, 64);
    high->set_pixel(0, 0, {1000, 2000, 3000, 65535});
    row.source = high;
    check(scene(row).render({0, 0, 1, 1}).pixel(0, 0) == retas::PreviewPixel{3, 7, 11, 255},
          "safe preparation normalizes wider bitmap source to byte cache explicitly");
    auto occupied = std::make_shared<retas::Raster>(1024, 1024);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            occupied->set_pixel(x * 256, y * 256, retas::Pixel::rgba8(0, 0, 0));
    auto empty = std::make_shared<retas::Raster>(1024, 1024);
    std::vector<retas::LightTableRow> rows(1025);
    rows[0].source = occupied;
    for (std::size_t i = 1; i < rows.size(); ++i) {
        rows[i].id = i;
        rows[i].source = empty;
    }
    const retas::LightTableScene costly(rows);
    const auto tile = costly.render_sparse({0, 0, 8, 8});
    check(tile.size() == 1 && tile.front().pixel(0, 0).a == 255 && tile.front().pixel(1, 0).a == 0,
          "transparent references preserve the occupied row and the adjacent empty pixel");
}
void document_source() {
    auto document = retas::make_document(3, 2);
    document.active_plane()->raster->set_pixel(0, 0, retas::Pixel::rgba8(17, 93, 201, 128));
    const auto archive = retas::encode_cel(document);
    const auto prepared = retas::prepare_light_table_source(document);
    check(prepared.depth == 32 && prepared.pixel(0, 0).a == 128 * 257, "CEL reference source uses byte depth");
    check(prepared.pixel(2, 1) == retas::Pixel{}, "reference preparation leaves background transparent white");
    check(retas::encode_cel(document) == archive, "source flattening preserves document serialization");
    document.active_plane()->raster->set_pixel(0, 0, retas::Pixel::rgba8(1, 2, 3, 2));
    check(retas::prepare_light_table_source(document).pixel(0, 0) == retas::Pixel::rgba8(1, 2, 3, 2),
          "single owner single plane preserves raw RGB at tiny alpha");
    auto hidden = *document.active_plane();
    hidden.common.flags[1] = 0;
    document.layers[0].planes.push_back(hidden);
    check(retas::prepare_light_table_source(document).pixel(0, 0) == retas::Pixel::rgba8(127, 127, 127, 2),
          "total plane count includes hidden sibling and selects unmat profile");
    check(retas::light_table_straight({185, 189, 255, 75}) == retas::PreviewPixel{16, 30, 255, 75},
          "unmat preserves reciprocal then multiply binary64 order");
    check(retas::light_table_straight({189, 189, 189, 99}) == retas::PreviewPixel{84, 84, 84, 99},
          "unmat reciprocal literal differs from direct division");
    auto under = retas::make_document(3, 2);
    under.active_plane()->raster->set_pixel(0, 0, retas::Pixel::rgba8(255, 0, 0));
    auto top = under.layers[0];
    top.common.opacity_mode = 4;
    top.planes[0].raster->tiles.clear();
    under.layers.push_back(top);
    check(retas::prepare_light_table_source(under).pixel(0, 0) == retas::Pixel::rgba8(255, 0, 0),
          "reference flattening visits layers behind main-only termination mode");
    auto mono = retas::make_document(3, 2);
    mono.layers[0].family = 0x11000800;
    mono.layers[0].common.opacity = 0;
    mono.layers[0].planes[0].family = 0x11010001;
    mono.active_plane()->raster->set_pixel(0, 0, retas::Pixel::rgba8(17, 93, 201, 128));
    check(retas::prepare_light_table_source(mono).pixel(0, 0) == retas::Pixel::rgba8(17, 93, 201, 128),
          "CEL material owners reset saved opacity to100 before reference flattening");
    mono.layers[0].common.flags[1] = 0;
    mono.layers[0].planes[0].common.flags[1] = 0;
    check(retas::prepare_light_table_source(mono, retas::LightTableSourceMode::OnlyLine).pixel(0, 0) ==
              retas::Pixel::rgba8(17, 93, 201, 128),
          "OnlyLine restores matching hidden material owner and plane");
    check(retas::prepare_light_table_source(mono, retas::LightTableSourceMode::OnlyPaint).pixel(0, 0) == retas::Pixel{},
          "OnlyPaint excludes unmatched family");
    check(retas::prepare_light_table_source(document, retas::LightTableSourceMode::OnlyLine)
              .same_pixels(retas::prepare_light_table_source(document)),
          "without material owners OnlyLine keeps ordinary imported bitmap source");
    auto multiple = retas::make_document(1, 1);
    multiple.layers[0].family = 0x11000800;
    multiple.layers[0].planes[0].family = 0x12000001;
    multiple.active_plane()->raster->set_pixel(0, 0, retas::Pixel::rgba8(1, 2, 3, 2));
    auto last = multiple.layers[0];
    last.planes[0].raster->tiles.clear();
    last.planes.push_back(last.planes[0]);
    multiple.layers.push_back(last);
    check(retas::prepare_light_table_source(multiple, retas::LightTableSourceMode::OnlyPaint).pixel(0, 0) ==
              retas::Pixel::rgba8(1, 2, 3, 2),
          "OnlyPaint copy flag accepts any owner with exactly one matching saved plane");
    for (auto& layer : multiple.layers)
        for (auto& plane : layer.planes)
            plane.family = 0x11010001;
    check(retas::prepare_light_table_source(multiple, retas::LightTableSourceMode::OnlyLine).pixel(0, 0) ==
              retas::Pixel::rgba8(127, 127, 127, 2),
          "OnlyLine copy flag uses only last matching owner unlike OnlyPaint");
    auto high = retas::make_document(1, 1, 64);
    high.active_plane()->common.opacity_mode = 5;
    high.active_plane()->raster->set_pixel(0, 0, {65534, 65534, 65534, 65535});
    check(retas::prepare_light_table_source(high).pixel(0, 0).a == 0,
          "single-copy64 white-key compares transferred high bytes");
    auto mask = retas::make_document(1, 1, 1);
    mask.layers[0].common.opacity = 50;
    auto& plane = *mask.active_plane();
    plane.common.flags[4] = 1;
    plane.common.color = std::uint64_t(17 * 257) | (std::uint64_t(34 * 257) << 16) | (std::uint64_t(51 * 257) << 32);
    plane.raster->tiles[{0, 0}] = std::make_shared<retas::Bytes>(plane.raster->tile_bytes(), 0);
    plane.raster->tiles.at({0, 0})->at(0) = 128;
    check(retas::prepare_light_table_source(mask).pixel(0, 0) == retas::Pixel::rgba8(137, 145, 154, 127),
          "single mask source ignores copy flag and preserves fixed material coverage");
    auto byte_mask = retas::make_document(1, 1, 8);
    byte_mask.active_plane()->common.flags[4] = 1;
    byte_mask.active_plane()->common.color = plane.common.color;
    byte_mask.active_plane()->raster->tiles[{0, 0}] =
        std::make_shared<retas::Bytes>(byte_mask.active_plane()->raster->tile_bytes(), 0);
    byte_mask.active_plane()->raster->tiles.at({0, 0})->at(0) = 128;
    check(retas::prepare_light_table_source(byte_mask).pixel(0, 0) == retas::Pixel::rgba8(136, 145, 153, 128),
          "byte mask source consumes fixed material rather than converting to black RGBA");
    for (int depth : {2, 16, 24}) {
        auto skipped = retas::make_document(1, 1, depth);
        auto& raster = *skipped.active_plane()->raster;
        raster.tiles[{0, 0}] = std::make_shared<retas::Bytes>(raster.tile_bytes(), 255);
        check(retas::prepare_light_table_source(skipped).pixel(0, 0) == retas::Pixel{},
              "default depth and empty-alpha RGB24 dispatch preserve transparent white");
    }
    auto high_dpi = retas::make_document(3, 3);
    auto& child = *high_dpi.active_plane();
    child.common.resolution *= 3;
    child.raster->resolution = child.common.resolution;
    child.raster->set_pixel(0, 0, retas::Pixel::rgba8(0, 0, 0));
    check(retas::prepare_light_table_source(high_dpi).pixel(0, 0) == retas::Pixel{},
          "uncertified source DPI ratio skips instead of modern resampling");
}
}  // namespace
int main() {
    try {
        placement();
        lifetime_and_rows();
        word_profiles();
        admission();
        document_source();
        std::cout << checks << " Light Table render checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "check " << checks << ": " << error.what() << '\n';
        return 1;
    }
}
