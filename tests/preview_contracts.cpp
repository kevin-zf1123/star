#include "retas/preview.hpp"
#include "retas/clipboard.hpp"
#include "retas/retas_resources.hpp"
#include "vector_paint_menu_cli_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
int checks{};
bool track_allocations{};
std::size_t allocation_bytes{};
struct AllocationMeasure {
    AllocationMeasure() {
        allocation_bytes = 0;
        track_allocations = true;
    }
    ~AllocationMeasure() { track_allocations = false; }
};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
const retas::Rect page{0, 0, 8, 8};
void accumulator() {
    const auto red = retas::preview_behind({}, {255, 0, 0, 128});
    check(red == retas::PreviewPixel{255, 127, 127, 128},
          "native cache stores complement-on-white RGB, not straight or premultiplied color");
    const auto stacked = retas::preview_behind(red, {0, 0, 255, 128});
    check(stacked == retas::PreviewPixel{192, 64, 127, 192},
          "front-to-back composition uses separate integer weight and remaining-alpha divisions");
    check(retas::preview_display(red) == retas::Pixel::rgba8(255, 127, 127) &&
              retas::preview_display(red, retas::Pixel::rgba8(0, 0, 255)) == retas::Pixel::rgba8(128, 0, 127),
          "display resolves native cache against the actual background without applying alpha a second time");
    check(retas::preview_display({0, 0, 0, 0}, retas::Pixel::rgba8(4, 8, 12)) == retas::Pixel::rgba8(4, 8, 12),
          "zero-alpha cache takes native direct-background fill regardless of latent RGB");
    check(retas::preview_behind({}, red) == retas::PreviewPixel{255, 191, 191, 128},
          "a flattened general helper undergoes the native second complement pass");
}
void layers_and_quantization() {
    auto data = retas::make_document(8, 8);
    data.active_plane()->raster->set_pixel(2, 2, retas::Pixel::rgba8(0, 0, 255, 128));
    auto upper = data.layers[0];
    upper.planes[0].raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    data.layers.push_back(upper);
    const auto bytes = retas::encode_cel(data);
    retas::PreviewScene scene(data);
    const auto image = scene.render(page);
    check(image.pixel(2, 2) == retas::PreviewPixel{192, 64, 127, 192},
          "later document layers render first as foreground");
    check(retas::encode_cel(data) == bytes,
          "preview snapshot and render do not mutate source content or serialization");
    data.layers[1].planes[0].raster->set_pixel(2, 2, retas::Pixel::rgba8(0, 255, 0));
    check(scene.render(page).pixel(2, 2) == image.pixel(2, 2),
          "prepared scene retains its source raster snapshot across a later edit");
    for (int depth : {32, 64}) {
        auto single = retas::make_document(8, 8, depth);
        single.layers[0].common.opacity = 50;
        single.active_plane()->common.opacity = 0;
        single.active_plane()->raster->set_pixel(
            2, 2, depth == 32 ? retas::Pixel::rgba8(255, 0, 0, 128) : retas::Pixel{65535, 0, 0, 32769});
        const auto result = retas::PreviewScene(single).render(page).pixel(2, 2);
        check(result == (depth == 32 ? retas::PreviewPixel{255, 191, 191, 64} : retas::PreviewPixel{255, 192, 192, 63}),
              "preview uses only owner density and preserves native 32/64 source alpha quantization differences");
        retas::PreviewOptions forced;
        forced.force_density = true;
        check(retas::PreviewScene(single, nullptr, {}, forced).render(page).pixel(2, 2) ==
                  retas::PreviewPixel{255, 127, 127, 128},
              "context force-density bypasses owner percent in both source depths without changing source RGB");
        single.active_plane()->common.opacity_mode = 5;
        single.layers[0].common.opacity = 100;
        single.active_plane()->raster->set_pixel(2, 2, {65535, 65535, 65535, 65535});
        check(!retas::PreviewScene(single).render(page).pixel(2, 2).a,
              "mode5 keys exact raw white before source sampling");
        if (depth == 64) {
            single.active_plane()->raster->set_pixel(2, 2, {65534, 65535, 65535, 65535});
            check(retas::PreviewScene(single).render(page).pixel(2, 2) == retas::PreviewPixel{255, 255, 255, 255},
                  "near-white 64-bit source becomes opaque white after quantization without being keyed away");
        }
    }
}
void damage_and_mask() {
    auto data = retas::make_document(8, 8);
    data.layers[0].common.x = -2;
    data.layers[0].common.y = 1;
    data.active_plane()->common.x = 300;
    data.active_plane()->common.y = -400;
    data.active_plane()->raster->set_pixel(3, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    const retas::PreviewScene scene(data);
    const auto full = scene.render(page), part = scene.render({1, 2, 3, 3});
    check(full.pixel(1, 3) == retas::PreviewPixel{255, 127, 127, 128},
          "preview uses owning layer placement once and ignores child metadata origin");
    for (int y = 2; y < 5; ++y)
        for (int x = 1; x < 4; ++x)
            check(part.pixel(x, y) == full.pixel(x, y),
                  "damage rendering is identical to the corresponding full cache pixels");
    data.active_plane()->common.opacity_mode = 4;
    data.layers[0].common.opacity = 50;
    retas::PreviewOptions options;
    options.plane_mode = true;
    const auto mask = retas::PreviewScene(data, nullptr, {}, options).render(page);
    check(mask.pixel(1, 3) == retas::PreviewPixel{64, 64, 64, 255} &&
              mask.pixel(0, 1) == retas::PreviewPixel{0, 0, 0, 255},
          "restricted active mask renders alpha as opaque gray, including zero pixels in present backing");
    check(retas::PreviewScene(data).render(page).pixel(1, 3) == retas::PreviewPixel{255, 191, 191, 64},
          "plane mode4 does not activate mask display without the separate plane-view setting");
    data.active_plane()->raster->tiles.clear();
    check(!retas::PreviewScene(data, nullptr, {}, options).render(page).pixel(1, 3).a,
          "missing mask backing does not create opaque black pixels");
    options.background = retas::Pixel::rgba8(20, 40, 60);
    check(retas::PreviewScene(data, nullptr, {}, options).render(page).pixel(7, 7) ==
              retas::PreviewPixel{20, 40, 60, 255},
          "native background materializes the cache after raster composition");
}
retas::FloatingCapture capture(retas::DocumentData data, retas::Rect selected = {1, 1, 3, 3}) {
    data.layers[0].common.flags[2] = 1;
    data.layers[0].planes[0].common.flags[2] = 1;
    return retas::prepare_floating_capture(data, retas::rectangle_selection(selected, {}, {8, 8}));
}
void general_floating() {
    auto data = retas::make_document(8, 8);
    data.active_plane()->raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    data.active_plane()->raster->set_pixel(5, 2, retas::Pixel::rgba8(0, 0, 255));
    auto moved = capture(data);
    auto floating = *moved.floating;
    floating.delta = {3, 0};
    const auto helper = retas::prepare_floating_preview(moved.remainder, floating);
    retas::PreviewScene scene(moved.remainder, &floating, helper);
    const auto image = scene.render(page);
    check(
        floating.kind == retas::FloatingKind::General && image.pixel(5, 2) == retas::PreviewPixel{128, 64, 191, 255},
        "general helper flattens once, composes a second time at stack front, then admits the original blue background");
    check(!image.pixel(2, 2).a && scene.floating_bounds() == retas::Rect{4, 1, 3, 3},
          "floating translation leaves the cut source empty and reports translated frame damage");
    const auto part = scene.render({4, 1, 3, 3});
    check(part.pixel(5, 2) == image.pixel(5, 2),
          "floating damage uses the same prepared helper and composition as a full render");
    floating.delta = {1, 0};
    check(retas::PreviewScene(moved.remainder, &floating, helper).render(page).pixel(3, 2) ==
              retas::PreviewPixel{255, 191, 191, 128},
          "moving reuses immutable helper pixels without re-flattening at their new coordinates");
    auto foreign = floating;
    foreign.layers = std::make_shared<const std::vector<retas::Layer>>(*floating.layers);
    bool rejected = false;
    try {
        retas::PreviewScene stale(moved.remainder, &foreign, helper);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "prepared helper rejects a replacement payload identity");
    for (bool explicit_target : {false, true}) {
        auto rebound = floating;
        if (explicit_target)
            rebound.target = retas::FloatingTarget{0, 0};
        else
            rebound.same_document_source = false;
        bool denied = false;
        try {
            retas::PreviewScene invalid(moved.remainder, &rebound, helper);
        } catch (const std::invalid_argument&) {
            denied = true;
        }
        check(denied, "a cached helper cannot bypass local provenance or explicit-target admission");
    }
    for (bool reuse : {false, true})
        for (int fault = 0; fault < 6; ++fault) {
            auto rebound = floating;
            auto target = moved.remainder;
            if (fault == 0)
                rebound.sources.reset();
            else {
                auto mapping = std::make_shared<std::vector<retas::FloatingSource>>(*rebound.sources);
                rebound.sources = mapping;
                if (fault == 1)
                    mapping->front().layer = target.layers.size();
                else if (fault == 2)
                    mapping->front().planes.front() = target.layers.front().planes.size();
                else if (fault == 3)
                    target.layers.front().family = 0x10010000;
                else if (fault == 4)
                    target.layers.front().planes.front().family = 0x11110002;
                else
                    mapping->front().planes.clear();
            }
            bool denied = false;
            try {
                retas::PreviewScene invalid(target, &rebound, reuse ? helper : nullptr);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(
                denied,
                "both new and reused previews reject missing, out-of-range, resized or replaced local source maps before display");
        }
    auto outside = retas::make_document(8, 8);
    outside.layers[0].common.width = 12;
    outside.active_plane()->common.width = 12;
    outside.active_plane()->raster = retas::Raster(12, 8);
    outside.active_plane()->raster->set_pixel(9, 2, retas::Pixel::rgba8(255, 0, 0));
    auto cut = capture(outside, {9, 1, 2, 3});
    auto offset = *cut.floating;
    offset.delta = {-7, 0};
    check(
        !retas::PreviewScene(cut.remainder, &offset).render(page).pixel(2, 2).a &&
            cut.floating->layers->front().planes.front().raster->pixel(9, 2).a,
        "local helper clips original flatten work to its initial page storage while preserving off-page captured payload for materialization");
}
void paint_mono_floating() {
    auto data = retas::make_document(8, 8);
    auto& layer = data.layers[0];
    layer.family = 0x11000800;
    layer.common.opacity = 25;
    layer.planes[0].family = 0x12100001;
    layer.planes[0].common.opacity = 0;
    layer.planes[0].raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    layer.planes[0].raster->set_pixel(3, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    auto line = layer.planes[0];
    line.family = 0x11110002;
    line.common.flags[2] = 0;
    line.raster = retas::Raster(8, 8);
    line.raster->set_pixel(5, 2, retas::Pixel::rgba8(0, 0, 255));
    layer.planes.push_back(line);
    auto moved = capture(data);
    auto floating = *moved.floating;
    floating.delta = {3, 0};
    const auto helper = retas::prepare_floating_preview(moved.remainder, floating);
    const auto image = retas::PreviewScene(moved.remainder, &floating, helper).render(page);
    check(floating.kind == retas::FloatingKind::PaintMono &&
              image.pixel(5, 2) == retas::PreviewPixel{191, 96, 160, 160},
          "Paint floating inserts below the original Line plane instead of flattening above the entire document");
    check(image.pixel(6, 2) == retas::PreviewPixel{255, 127, 127, 128},
          "PaintMono helper copies raw alpha and uses fresh density100 despite original layer25 and plane0");
    auto second = moved.remainder.layers[0];
    for (auto& plane : second.planes)
        plane.raster = retas::Raster(8, 8);
    moved.remainder.layers.push_back(second);
    moved.remainder.layers[0].planes[0].common.flags[1] = 0;
    check(
        retas::PreviewScene(moved.remainder, &floating, helper).render(page).pixel(6, 2) ==
            retas::PreviewPixel{255, 64, 64, 192},
        "family insertion occurs in every visible PaintMono owner, including before a hidden original matching plane");
    moved.remainder.current_layer = -1;
    retas::PreviewOptions restricted;
    restricted.plane_mode = true;
    check(retas::PreviewScene(moved.remainder, &floating, {}, restricted).render(page).pixel(6, 2) ==
              retas::PreviewPixel{255, 64, 64, 192},
          "live PaintMono insertion bypasses the ordinary restricted current-layer/mode4 dispatch");
    for (bool duplicate : {false, true}) {
        auto malformed = floating;
        auto layers = std::make_shared<std::vector<retas::Layer>>(*floating.layers);
        if (duplicate)
            layers->front().planes.push_back(layers->front().planes.front());
        else
            layers->front().planes.front().family = 0x10000001;
        malformed.layers = layers;
        bool denied = false;
        try {
            retas::prepare_floating_preview(moved.remainder, malformed);
        } catch (const std::invalid_argument&) {
            denied = true;
        }
        check(denied, "PaintMono preview rejects duplicate or unmapped planes rather than silently discarding payload");
    }
}
void foreign_general_preview() {
    for (int depth : {32, 64}) {
        auto source = retas::make_document(16, 12, depth);
        source.layers[0].common.x = 2;
        source.layers[0].common.y = -1;
        source.active_plane()->raster->set_pixel(1, 2, retas::Pixel::rgba8(255, 0, 0, 128));
        source.active_plane()->raster->set_pixel(12, 4, retas::Pixel::rgba8(0, 0, 255));
        retas::FloatingSelection exported;
        exported.kind = retas::FloatingKind::General;
        exported.layers = std::make_shared<const std::vector<retas::Layer>>(source.layers);
        exported.capture_frame = {0, 0, 18, 12};
        exported.tight_bounds = {2, 0, 14, 10};
        auto target = retas::make_document(8, 8);
        target.layers.clear();
        target.current_layer = -1;
        const auto target_before = retas::encode_cel(target), source_before = retas::encode_cel(source);
        const auto imported = retas::prepare_plain_paste(target, exported);
        auto live = *imported.floating;
        const auto helper = retas::prepare_floating_preview(target, live);
        const retas::PreviewScene initial(target, &live, helper);
        const auto first = initial.render(page);
        check(
            first.pixel(3, 1) == retas::PreviewPixel{255, 191, 191, 128} && !first.pixel(4, 4).a,
            "foreign general helper renders source origin through both complement passes without local target membership");
        live.delta = {-10, 1};
        const retas::PreviewScene moved(target, &live, helper);
        const auto image = moved.render(page);
        check(
            image.pixel(4, 4) == retas::PreviewPixel{0, 0, 255, 255} && !image.pixel(3, 1).a &&
                moved.floating_bounds() == retas::Rect{0, 1, 6, 7},
            "oversized foreign helper retains originally off-page pixels and reveals them after translation using the same cache");
        check(moved.render({3, 3, 3, 3}).pixel(4, 4) == image.pixel(4, 4) &&
                  retas::PreviewScene(target, &live).render(page).pixels() == image.pixels(),
              "foreign cached, rebuilt and damage previews agree after movement");
        check(initial.render(page).pixels() == first.pixels() && retas::encode_cel(target) == target_before &&
                  retas::encode_cel(source) == source_before &&
                  retas::encode_offscreen(*live.layers->front().planes[0].raster) ==
                      retas::encode_offscreen(*source.active_plane()->raster),
              "foreign previews preserve target, original source, high-depth payload bytes and older scene snapshots");
        for (int fault = 0; fault < 4; ++fault) {
            auto stale = live;
            if (fault == 0)
                stale.layers = std::make_shared<const std::vector<retas::Layer>>(*live.layers);
            if (fault == 1)
                stale.capture_frame.width = 19;
            if (fault == 2)
                stale.tight_bounds.width = 13;
            if (fault == 3)
                stale.kind = retas::FloatingKind::PaintMono;
            bool denied = false;
            try {
                retas::PreviewScene scene(target, &stale, helper);
            } catch (const std::invalid_argument&) {
                denied = true;
            }
            check(denied,
                  "foreign cache rejects changed payload identity, storage, tight frame and unsupported family kind");
        }
    }
    auto source = retas::make_document(8, 8);
    source.active_plane()->raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0));
    const auto local = capture(source);
    const auto local_helper = retas::prepare_floating_preview(local.remainder, *local.floating);
    auto foreign = *local.floating;
    foreign.same_document_source = false;
    foreign.sources.reset();
    bool denied = false;
    try {
        retas::PreviewScene scene(local.remainder, &foreign, local_helper);
    } catch (const std::invalid_argument&) {
        denied = true;
    }
    check(
        denied,
        "local helper identity cannot be reused for an unrelated foreign admission even with matching page and payload");
    const auto imported = retas::prepare_plain_paste(source, foreign);
    auto invalid = *imported.floating;
    auto layers = std::make_shared<std::vector<retas::Layer>>(*invalid.layers);
    layers->front().planes[0].family = 0x20000200;
    invalid.layers = layers;
    denied = false;
    try {
        retas::prepare_floating_preview(source, invalid);
    } catch (const std::invalid_argument&) {
        denied = true;
    }
    check(denied, "foreign preview does not admit special plane families through the generic helper renderer");
}
void opaque_layers_and_backing() {
    for (int depth : {32, 64})
        for (int density : {0, 50, 100}) {
            auto data = retas::make_document(8, 8, depth);
            data.layers[0].common.opacity_mode = 2;
            data.layers[0].common.opacity = density;
            data.active_plane()->common.flags[4] = 1;
            data.active_plane()->common.color = 0xffffffffffffffffull;
            data.active_plane()->raster->set_pixel(
                2, 2, depth == 32 ? retas::Pixel::rgba8(200, 100, 50, 0) : retas::Pixel{0x1234, 0x5678, 0x9abc, 0});
            check(
                retas::PreviewScene(data).render(page).pixel(2, 2) ==
                    (depth == 32 ? retas::PreviewPixel{200, 100, 50, 255} : retas::PreviewPixel{0x12, 0x56, 0x9a, 255}),
                "opaque owner mode ignores density and source alpha while fixed-color RGB remains unused in 32/64 kernels");
        }
    auto data = retas::make_document(8, 8);
    data.active_plane()->raster->set_pixel(7, 7, retas::Pixel::rgba8(0, 0, 255));
    auto upper = retas::make_document(4, 4).layers[0];
    upper.common.opacity_mode = 2;
    upper.planes[0].raster->set_pixel(2, 2, retas::Pixel::rgba8(200, 100, 50, 0));
    data.layers.push_back(upper);
    const auto image = retas::PreviewScene(data).render(page);
    check(image.pixel(0, 0) == retas::PreviewPixel{255, 255, 255, 255} && !image.pixel(7, 7).a,
          "opaque owner terminates lower layers even outside its own logical source bounds");
    auto sparse = retas::make_document(500, 1);
    sparse.layers[0].common.opacity_mode = 2;
    sparse.active_plane()->raster->set_pixel(0, 0, retas::Pixel::rgba8(20, 40, 60, 0));
    const auto sparse_image = retas::PreviewScene(sparse).render({0, 0, 500, 1});
    check(sparse_image.pixel(0, 0) == retas::PreviewPixel{20, 40, 60, 255} &&
              sparse_image.pixel(300, 0) == retas::PreviewPixel{255, 255, 255, 255},
          "opaque missing source blocks supply white behind-fill rather than revealing lower pixels");
    auto line = retas::make_document(500, 1, 1);
    line.layers[0].common.opacity_mode = 2;
    line.layers[0].common.opacity = 0;
    auto bytes = std::make_shared<retas::Bytes>(8192, 0);
    (*bytes)[0] = 0x80;
    line.active_plane()->raster->tiles[{0, 0}] = bytes;
    const auto binary = retas::PreviewScene(line).render({0, 0, 500, 1});
    check(
        binary.pixel(0, 0) == retas::PreviewPixel{0, 0, 0, 255} && !binary.pixel(1, 0).a &&
            binary.pixel(300, 0) == retas::PreviewPixel{255, 255, 255, 255},
        "one-bit opaque mode distinguishes zero bits in present blocks from missing blocks and forces full owner density");
}
void helper_visibility_and_invalid_storage() {
    auto data = retas::make_document(8, 8);
    data.active_plane()->raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    auto moved = capture(data);
    auto floating = *moved.floating;
    auto layers = std::make_shared<std::vector<retas::Layer>>(*floating.layers);
    floating.layers = layers;
    layers->front().common.flags[1] = 0;
    retas::PreviewOptions restricted;
    restricted.plane_mode = true;
    check(retas::PreviewScene(moved.remainder, &floating, {}, restricted).render(page).pixel(2, 2) ==
              retas::PreviewPixel{255, 191, 191, 128},
          "restricted general helper directly reaches the first clone plane even when the clone layer is hidden");
    layers->front().planes.front().common.flags[1] = 0;
    check(!retas::PreviewScene(moved.remainder, &floating, {}, restricted).render(page).pixel(2, 2).a,
          "the direct clone-plane render still uses the native plane visibility wrapper");
    for (int fault = 0; fault < 3; ++fault) {
        auto invalid = data;
        if (fault == 0)
            invalid.active_plane()->raster->tiles[{0, 0}].reset();
        else if (fault == 1)
            invalid.active_plane()->raster->tiles[{1, 0}] = std::make_shared<retas::Bytes>(262144, 0);
        else
            invalid.active_plane()->raster->tiles[{0, 0}] = std::make_shared<retas::Bytes>(3, 0);
        bool denied = false;
        try {
            retas::PreviewScene scene(invalid);
        } catch (const std::invalid_argument&) {
            denied = true;
        }
        check(denied, "preview rejects null, outside-logical-image and truncated source blocks before sampling");
    }
    auto invalid = retas::make_document(8, 8, 1);
    invalid.base.dpi = 1e308;
    invalid.layers.front().common.resolution = 1e308;
    for (auto& length : invalid.base.lengths)
        length.reference = 1e308;
    invalid.active_plane()->common.resolution = std::numeric_limits<double>::infinity();
    invalid.active_plane()->raster->resolution = std::numeric_limits<double>::infinity();
    bool denied = false;
    try {
        retas::PreviewScene scene(invalid);
    } catch (const std::invalid_argument&) {
        denied = true;
    }
    check(denied, "overflowing DPI ratios cannot admit nonfinite one-bit source resolutions");
}
void scaled_line_and_background_order() {
    for (int scale : {2, 4, 8}) {
        auto data = retas::make_document(8, 8, 1);
        auto& plane = *data.active_plane();
        plane.common.width = 8 * scale;
        plane.common.height = 8 * scale;
        plane.common.resolution = 144 * scale;
        plane.raster = retas::Raster(8 * scale, 8 * scale, 1, 144 * scale);
        auto bytes = std::make_shared<retas::Bytes>(8192, 0);
        // One-quarter covered source cell; independently known native 2x,
        // 4x and 8x tables all produce coverage63 before owner density.
        for (int count = 0; count < scale * scale / 4; ++count) {
            const int x = 2 * scale + count % scale, y = 2 * scale + count / scale;
            (*bytes)[std::size_t(y) * 32 + x / 8] |= std::uint8_t(0x80 >> (x % 8));
        }
        plane.raster->tiles[{0, 0}] = bytes;
        data.layers[0].common.opacity = 50;
        check(retas::PreviewScene(data).render(page).pixel(2, 2) == retas::PreviewPixel{224, 224, 224, 31},
              "high-DPI one-bit coverage feeds the same complement cache with native per-cell integer sampling");
    }
    auto data = retas::make_document(8, 8);
    data.layers[0].family = 0x14002000;
    data.layers[0].common.flags[4] = 1;
    data.layers[0].common.color = 0xffff00000000ffffull;
    auto top = data.layers[0];
    top.common.color = 0xffffffff00000000ull;
    data.layers.push_back(top);
    check(retas::PreviewScene(data).render(page).pixel(7, 7) == retas::PreviewPixel{0, 0, 255, 255},
          "first visible background family in front-to-back order supplies the final background");
    data.layers[1].common.opacity_mode = 4;
    check(!retas::PreviewScene(data).render(page).pixel(7, 7).a,
          "mode4 stack termination happens before that layer or a lower layer can supply background color");
}
void paint_owner_mode4_stack() {
    using namespace retas;
    namespace f = retas_cli_paint_edit_fixture;
    for (int depth : {32, 64})
        for (unsigned family : {0x21200000u, 0x20800000u})
            for (int mode : {1, 4}) {
                auto data = decode_cel(f::source(depth, family));
                data.layers[0].common.opacity_mode = mode;
                auto lower = make_document(16, 16, depth, 144), upper = make_document(16, 16, depth, 144);
                lower.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(0, 255, 0));
                upper.active_plane()->raster->set_pixel(1, 0, Pixel::rgba8(255, 0, 0));
                data.layers.insert(data.layers.begin(), lower.layers[0]);
                data.layers.push_back(upper.layers[0]);
                data.current_layer = 1;
                const auto before = encode_cel(data);
                check(!data.has_unrendered_content(),
                      "normal image consumer admits Paint/Select owner1/4 in a real three-layer stack");
                for (int target : {32, 64}) {
                    const auto image = data.composite(target), exported = render_retas_image_base(data, target);
                    for (int y = 0; y < 16; ++y)
                        for (int x = 0; x < 16; ++x) {
                            Pixel expected;
                            if (y == 0 && x == 0)
                                expected = Pixel::rgba8(0, 255, 0);
                            if (y == 0 && x == 1)
                                expected = Pixel::rgba8(255, 0, 0);
                            for (std::size_t i = 0; i < f::rectangles.size(); ++i) {
                                const auto r = f::rectangles[i];
                                if (x >= r.x && x < r.x + r.width && y >= r.y && y < r.y + r.height)
                                    expected = i              ? Pixel::rgba8(0, 0, 255)
                                               : target == 64 ? Pixel{0x1111, 0x2222, 0x3333, 0x1234}
                                                              : Pixel::rgba8(0x11, 0x22, 0x33, 0x12);
                            }
                            check(
                                image.pixel(x, y) == expected,
                                "normal RGBA retains lower layer and original solid/Grad/Texture for both owner modes");
                            auto native_expected = expected;
                            if (expected.a && expected.a != 65535)
                                native_expected =
                                    target == 64 ? Pixel{0x1115, 0x222b, 0x3333, 0x1234} : Pixel::rgba8(28, 42, 56, 18);
                            if (target == 64 && depth == 32 && y == 0 && (x == 0 || x == 1))
                                native_expected.a = 65280;
                            check(
                                exported.pixel(x, y) == native_expected,
                                "native image applies typed root transfer and one normalization across the three-owner stack");
                            if (target == 32)
                                check(data.composite_pixel(x, y) == expected,
                                      "normal point consumer also keeps layers below owner4");
                        }
                }
                const auto main = PreviewScene(data).render({0, 0, 16, 16});
                check(main.pixel(0, 0) == (mode == 4 ? PreviewPixel{} : PreviewPixel{0, 255, 0, 255}) &&
                          main.pixel(1, 0) == PreviewPixel{255, 0, 0, 255} &&
                          main.pixel(11, 3) == PreviewPixel{0, 0, 255, 255},
                      "main preview draws owner4 then stops below it while retaining already processed foreground");
                PreviewOptions reference;
                reference.reference_source = true;
                const auto helper = PreviewScene(data, nullptr, {}, reference).render({0, 0, 16, 16});
                check(helper.pixel(0, 0) == PreviewPixel{0, 255, 0, 255} &&
                          helper.pixel(1, 0) == PreviewPixel{255, 0, 0, 255},
                      "reference helper flatten keeps its independent complete stack for owner4");
                check(encode_cel(data) == before, "both consumer stack profiles preserve the complete source CEL");
            }
}
void shared_helper_allocation() {
    auto data = retas::make_document(2048, 2048);
    data.layers.front().family = 0x11000800;
    data.layers.front().common.flags[2] = 1;
    auto& plane = *data.active_plane();
    plane.family = 0x12100001;
    plane.common.flags[2] = 1;
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x)
            plane.raster->set_pixel(x * 256 + 1, y * 256 + 1, retas::Pixel::rgba8(255, 0, 0, 128));
    auto captured = retas::prepare_floating_capture(data, retas::full_selection(2048, 2048));
    const auto helper = retas::prepare_floating_preview(captured.remainder, *captured.floating);
    const auto empty = captured.remainder.layers.front();
    for (int i = 0; i < 1024; ++i)
        captured.remainder.layers.push_back(empty);
    const auto scene = [&] {
        AllocationMeasure measure;
        return retas::PreviewScene(captured.remainder, captured.floating.get(), helper);
    }();
    check(allocation_bytes < 1024 * 1024,
          "1025 matching owners share the 64-tile helper rather than copying its tile map for every insertion");
    check(scene.render({1, 1, 1, 1}).pixel(1, 1).a == 255,
          "the shared large-stack scene still renders a bounded damage region");
}
void block_corner_damage() {
    auto data = retas::make_document(264, 264);
    auto& layer = data.layers.front();
    layer.common.width = layer.common.height = 260;
    layer.common.opacity_mode = 2;
    auto& plane = layer.planes.front();
    plane.common.width = plane.common.height = 260;
    plane.raster = retas::Raster(260, 260);
    plane.raster->set_pixel(255, 255, retas::Pixel::rgba8(255, 0, 0, 0));
    plane.raster->set_pixel(256, 256, retas::Pixel::rgba8(0, 255, 0, 0));
    retas::PreviewOptions options;
    options.background = retas::Pixel::rgba8(0, 0, 255);
    const retas::PreviewScene scene(data, nullptr, {}, options);
    const auto full = scene.render(scene.page_bounds()), damage = scene.render({254, 254, 10, 10});
    check(full.pixel(255, 255) == retas::PreviewPixel{255, 0, 0, 255} &&
              full.pixel(256, 256) == retas::PreviewPixel{0, 255, 0, 255} &&
              full.pixel(256, 255) == retas::PreviewPixel{255, 255, 255, 255} &&
              full.pixel(260, 260) == retas::PreviewPixel{0, 0, 255, 255},
          "block-corner fixture distinguishes present latent RGB, missing-white fill and logical-edge background");
    for (int y = 254; y < 264; ++y)
        for (int x = 254; x < 264; ++x)
            check(full.pixel(x, y) == damage.pixel(x, y),
                  "damage spanning four tiles and the logical source edge exactly matches full rendering");
}
void reference_cache_math() {
    retas::PreviewReferenceOptions options;
    const auto blue = retas::preview_reference_behind({}, {0, 0, 255, 128}, options);
    check(blue == retas::PreviewPixel{127, 127, 255, 128},
          "a transparent LightTable row first accumulates its complement into the set cache");
    const retas::PreviewPixel cel{255, 127, 127, 128};
    check(retas::preview_cache_behind(cel, blue) == retas::PreviewPixel{192, 64, 127, 192},
          "LightTable set-to-main RGB uses remaining destination coverage without multiplying source alpha again");
    check(retas::preview_behind(cel, blue) == retas::PreviewPixel{224, 96, 127, 192},
          "ordinary source composition is observably different from the native accumulated-cache operation");
    check(retas::preview_cache_behind({}, blue) == blue,
          "a translucent set cache retains its already accumulated RGB over an empty main cache");
    check(retas::preview_cache_behind({1, 2, 3, 0}, {20, 40, 60, 255}) == retas::PreviewPixel{20, 40, 60, 255},
          "opaque cache directly replaces a zero-alpha destination including latent RGB");
    check(retas::preview_cache_behind(cel, {0, 0, 0, 0}) == cel &&
              retas::preview_cache_behind({4, 8, 12, 255}, blue) == retas::PreviewPixel{4, 8, 12, 255},
          "zero-alpha reference and opaque Cel guards prevent RGB changes");
    options.effective_opacity_percent = 25;
    const auto first = retas::preview_reference_behind({}, {255, 0, 0, 128}, options);
    check(first == retas::PreviewPixel{255, 223, 223, 32},
          "LightTable percent scales to 256 before source alpha, independently of raster density255");
    options.effective_opacity_percent = 50;
    check(retas::preview_reference_behind(first, {0, 0, 255, 128}, options) == retas::PreviewPixel{200, 168, 223, 88},
          "later reference rows are behind earlier rows with separate alpha and coverage divisions");
    options.effective_opacity_percent = 1;
    check(retas::preview_reference_behind({}, {255, 0, 0, 255}, options) == retas::PreviewPixel{255, 253, 253, 2},
          "one-percent LightTable opacity uses rtMulDiv(256,1,100)=3 rather than truncation");
    options.effective_opacity_percent = 50;
    options.see_through = false;
    check(retas::preview_reference_behind({50, 60, 70, 100}, {255, 0, 0, 128}, options) ==
              retas::PreviewPixel{255, 192, 192, 255},
          "non-see-through Color replaces even a partially covered destination with a white-matted opaque row");
    options.mode = retas::PreviewReferenceMode::Halftone;
    options.monotone_color = retas::Pixel::rgba8(20, 40, 60);
    check(retas::preview_reference_behind({}, {255, 0, 0, 128}, options) == retas::PreviewPixel{248, 241, 241, 255},
          "non-see-through mapped colors square the native weight instead of using the ordinary Color branch");
    options.effective_opacity_percent = 100;
    options.see_through = true;
    check(retas::preview_reference_behind({}, {16, 32, 64, 255}, options) == retas::PreviewPixel{18, 36, 62, 255},
          "halftone shifts source and tint channels separately");
    options.mode = retas::PreviewReferenceMode::Monotone;
    check(retas::preview_reference_behind({}, {16, 32, 64, 255}, options) == retas::PreviewPixel{55, 72, 89, 255},
          "monotone uses weighted luminance and signed downward rounding for tint products");
    options.color_mapping_applied = true;
    options.see_through = false;
    options.effective_opacity_percent = 50;
    check(retas::preview_reference_behind({}, {0, 0, 255, 255}, options) == retas::PreviewPixel{192, 192, 255, 255},
          "already mapped reference adapters skip tint mapping while retaining the mapped-mode squared weight");
    check(retas::preview_reference_behind(cel, {0, 0, 0, 0}, options) == cel,
          "transparent row samples do not become opaque under color mapping");
    for (int percent : {-1, 101}) {
        options.effective_opacity_percent = percent;
        bool denied = false;
        try {
            retas::preview_reference_behind({}, {}, options);
        } catch (const std::invalid_argument&) {
            denied = true;
        }
        check(denied, "reference opacity outside the native percent domain is rejected");
    }
}
void staged_background() {
    auto data = retas::make_document(8, 8);
    data.active_plane()->raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    retas::PreviewOptions options;
    options.background = retas::Pixel::rgba8(0, 255, 0);
    const retas::PreviewScene scene(data, nullptr, {}, options);
    auto content = scene.render_layers(page);
    check(content.pixel(2, 2) == retas::PreviewPixel{255, 127, 127, 128} && !content.pixel(7, 7).a,
          "render_layers retains transparency before LightTable and background");
    const auto blue = retas::preview_reference_behind({}, {0, 0, 255, 128});
    content.set_pixel(2, 2, retas::preview_cache_behind(content.pixel(2, 2), blue));
    scene.finish_background(content);
    check(content.pixel(2, 2) == retas::PreviewPixel{129, 64, 64, 255} &&
              content.pixel(7, 7) == retas::PreviewPixel{0, 255, 0, 255},
          "the native background resolves only after the independent LightTable set enters the main cache");
    auto unchanged = scene.render_layers(page);
    scene.finish_background(unchanged);
    check(unchanged.pixels() == scene.render(page).pixels(),
          "the staged no-reference path exactly preserves the original render API");
    auto damage = scene.render_layers({2, 2, 1, 1});
    damage.set_pixel(2, 2, retas::preview_cache_behind(damage.pixel(2, 2), blue));
    scene.finish_background(damage);
    check(damage.pixel(2, 2) == content.pixel(2, 2),
          "reference/background stages give identical full and damage pixels");
    retas::PreviewImage outside({-1, -1, 3, 3});
    scene.finish_background(outside);
    check(!outside.pixel(-1, -1).a && outside.pixel(0, 0) == retas::PreviewPixel{0, 255, 0, 255},
          "background finishing clips an externally supplied image to the scene page");
}
void color_check_cache() {
    check(retas::preview_color_check({12, 34, 56, 0}, true, false) == retas::Pixel::rgba8(255, 255, 255),
          "zero-alpha ColorCheck is white regardless of latent cache RGB");
    check(retas::preview_color_check({255, 255, 255, 255}, true, false) == retas::Pixel::rgba8(0, 0, 0),
          "opaque white is painted coverage, not an unfilled ColorCheck hole");
    const auto red = retas::preview_behind({}, {255, 0, 0, 128});
    check(retas::preview_color_check(red, true, false) == retas::Pixel::rgba8(127, 127, 127),
          "primary preservation tests actual complement-cache RGB, not the original translucent red source");
    check(retas::preview_color_check(red, true, true) == retas::Pixel::rgba8(0, 0, 0),
          "PaintMono presence selects binary coverage for a nonprimary cache sample");
    check(retas::preview_color_check({255, 0, 0, 128}, true, false) == retas::Pixel::rgba8(128, 0, 0) &&
              retas::preview_color_check({255, 0, 0, 128}, true, true) == retas::Pixel::rgba8(255, 0, 0),
          "an exact primary cache sample uses the separate ordinary and PaintMono postprocessing branches");
    check(retas::preview_color_check({0, 255, 0, 255}, false, false) == retas::Pixel::rgba8(0, 0, 0),
          "disabling primary preservation still converts opaque primary cache pixels to black");
    for (auto color :
         {retas::PreviewPixel{255, 0, 0, 33}, retas::PreviewPixel{0, 255, 0, 33}, retas::PreviewPixel{0, 0, 255, 33}}) {
        const auto expected = retas::Pixel::rgba8(color.r ? 32 : 0, color.g ? 32 : 0, color.b ? 32 : 0);
        check(retas::preview_color_check(color, true, false) == expected,
              "partial primary scaling retains the stored reciprocal and binary64 truncation at alpha33");
    }
    for (auto family : {0x10000400u, 0x10010000u, 0x10040000u, 0x18004000u, 0x40000800u, 0x40020000u, 0x48040800u}) {
        auto data = retas::make_document(8, 8);
        data.layers.front().common.flags[2] = 0;
        data.active_plane()->raster->set_pixel(2, 2, retas::Pixel::rgba8(0, 0, 255));
        auto upper = retas::make_document(8, 8).layers.front();
        upper.family = 0x10000400;
        upper.common.flags[2] = 1;
        upper.planes.front().common.flags[2] = 1;
        upper.planes.front().raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0, 128));
        data.layers.push_back(upper);
        auto auxiliary = retas::make_document(8, 8).layers.front();
        auxiliary.family = family;
        auxiliary.common.flags[2] = 0;
        auxiliary.planes.front().raster->set_pixel(6, 6, retas::Pixel::rgba8(0, 255, 0));
        data.layers.push_back(auxiliary);
        const auto captured =
            retas::prepare_floating_capture(data, retas::rectangle_selection({1, 1, 3, 3}, {}, {8, 8}));
        const auto helper = retas::prepare_floating_preview(captured.remainder, *captured.floating);
        retas::PreviewOptions check_options;
        check_options.color_check = true;
        const auto normal = retas::PreviewScene(captured.remainder, captured.floating.get(), helper).render(page);
        const retas::PreviewScene scene(captured.remainder, captured.floating.get(), helper, check_options);
        const auto checked = scene.render(page);
        check(checked.pixel(2, 2) == retas::PreviewPixel{128, 64, 191, 255} &&
                  checked.pixel(2, 2) == normal.pixel(2, 2),
              "ColorCheck retains kind1 from an excluded family without renumbering its source map");
        check(!checked.pixel(6, 6).a && normal.pixel(6, 6) == retas::PreviewPixel{0, 255, 0, 255},
              "ColorCheck filters ordinary auxiliary content before composition and leaves normal rendering intact");
        check(scene.render({2, 2, 5, 5}).pixel(2, 2) == checked.pixel(2, 2),
              "filtered floating damage uses the full render's helper and layer collection");
    }
    auto paint = retas::make_document(8, 8);
    paint.layers.front().family = 0x11000800;
    paint.active_plane()->family = 0x12100001;
    paint.active_plane()->raster->set_pixel(2, 2, retas::Pixel::rgba8(255, 0, 0, 128));
    auto captured = capture(paint);
    auto auxiliary = retas::make_document(8, 8).layers.front();
    auxiliary.family = 0x10000400;
    auxiliary.planes.front().raster->set_pixel(2, 2, retas::Pixel::rgba8(0, 255, 0));
    captured.remainder.layers.push_back(auxiliary);
    retas::PreviewOptions options;
    options.color_check = true;
    const auto checked = retas::PreviewScene(captured.remainder, captured.floating.get(), {}, options).render(page);
    check(captured.floating->kind == retas::FloatingKind::PaintMono &&
              checked.pixel(2, 2) == retas::PreviewPixel{255, 127, 127, 128},
          "ColorCheck retains the PaintMono helper while removing an ordinary auxiliary foreground");
}
}  // namespace
void* operator new(std::size_t size) {
    if (void* pointer = std::malloc(size ? size : 1)) {
        if (track_allocations)
            allocation_bytes += size;
        return pointer;
    }
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete(void* pointer) noexcept {
    std::free(pointer);
}
void operator delete[](void* pointer) noexcept {
    std::free(pointer);
}
void operator delete(void* pointer, std::size_t) noexcept {
    std::free(pointer);
}
void operator delete[](void* pointer, std::size_t) noexcept {
    std::free(pointer);
}
int main() {
    try {
        accumulator();
        layers_and_quantization();
        damage_and_mask();
        general_floating();
        paint_mono_floating();
        foreign_general_preview();
        opaque_layers_and_backing();
        helper_visibility_and_invalid_storage();
        scaled_line_and_background_order();
        paint_owner_mode4_stack();
        shared_helper_allocation();
        block_corner_damage();
        reference_cache_math();
        staged_background();
        color_check_cache();
        std::cout << checks << " preview contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
