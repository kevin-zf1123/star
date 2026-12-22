#include "retas/airbrush_effect.hpp"
#include "retas/fill.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
#include <stdexcept>

namespace {
int checks{};
long fail_after = -1, stop_after = -1;
std::stop_source* allocation_stop{};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
retas::DocumentData fixture(int width, int height, int depth = 32, double dpi = 144) {
    auto data = retas::make_document(width, height, depth, dpi);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
void paint(retas::Raster& raster) {
    for (int y = 0; y < raster.height; ++y)
        for (int x = 0; x < raster.width; ++x) {
            const unsigned v = unsigned(x * 371 + y * 719 + 17);
            if (raster.depth == 32)
                raster.set_pixel(
                    x, y, retas::Pixel::rgba8(v % 256, (v * 3) % 256, (v * 7) % 256, (x + y) % 4 ? 1 + v % 255 : 0));
            else
                raster.set_pixel(x, y,
                                 {std::uint16_t(v * 31), std::uint16_t(v * 53), std::uint16_t(v * 71),
                                  std::uint16_t((x + y) % 4 ? 1 + v % 65534 : 0)});
        }
}
// Independent direct square oracle: enumerate source coordinates for every
// destination and quantize the final writer independently of Raster::set_pixel.
retas::Raster oracle(const retas::Raster& source, int radius, retas::Rect work,
                     const std::optional<retas::RasterSelection>& selection = {}) {
    auto output = source;
    for (int y = 0; y < source.height; ++y)
        for (int x = 0; x < source.width; ++x) {
            if (!work.contains(x, y) || (selection && !selection->contains(x, y)))
                continue;
            std::uint64_t t{}, p{}, a{}, r{}, g{}, b{};
            for (int yy = std::max(0, y - radius); yy < std::min(source.height, y + radius + 1); ++yy)
                for (int xx = std::max(0, x - radius); xx < std::min(source.width, x + radius + 1); ++xx) {
                    if (selection && !selection->contains(xx, yy))
                        continue;
                    const auto pixel = source.pixel(xx, yy);
                    ++t;
                    a += pixel.a;
                    if (pixel.a) {
                        ++p;
                        r += pixel.r;
                        g += pixel.g;
                        b += pixel.b;
                    }
                }
            retas::Pixel pixel{std::uint16_t(p ? r / p : 65535), std::uint16_t(p ? g / p : 65535),
                               std::uint16_t(p ? b / p : 65535), std::uint16_t(t ? a / t : 0)};
            if (source.depth == 32)
                pixel = retas::Pixel::rgba8(pixel.r / 256, pixel.g / 256, pixel.b / 256, pixel.a / 256);
            output.set_pixel(x, y, pixel);
        }
    return output;
}
retas::Bytes atomic_bytes(const retas::DocumentData& data) {
    retas::Writer writer;
    writer.section(retas::encode_cel(data));
    // Also capture every backing byte, independently of pixels_changed and
    // CEL preview resampling; a shared-pointer snapshot alone cannot detect
    // accidental in-place writes to a shared tile.
    for (const auto& [coordinate, tile] : data.active_plane()->raster->tiles) {
        writer.i32(coordinate.x);
        writer.i32(coordinate.y);
        writer.section(*tile);
    }
    return std::move(writer.data);
}
void unchanged(const retas::DocumentData& current, const retas::DocumentData& before, const retas::Bytes& bytes) {
    check(atomic_bytes(current) == bytes, "failed/cancelled operation preserves CEL and every raster backing byte");
    check(current.active_plane()->pixels_changed == before.active_plane()->pixels_changed,
          "failed/cancelled operation preserves dirty marker");
    check(current.active_plane()->raster->tiles == before.active_plane()->raster->tiles,
          "failed/cancelled operation preserves original tile ownership");
}
}  // namespace
void* operator new(std::size_t size) {
    if (fail_after >= 0 && fail_after-- == 0)
        throw std::bad_alloc();
    if (stop_after >= 0 && stop_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (auto* memory = std::malloc(size ? size : 1))
        return memory;
    throw std::bad_alloc();
}
void operator delete(void* memory) noexcept {
    std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
    std::free(memory);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* memory) noexcept {
    std::free(memory);
}
void operator delete[](void* memory, std::size_t) noexcept {
    std::free(memory);
}

int main() {
    using namespace retas;
    try {
        check(AirbrushEffectSettings{}.effect_size_mm == 1 && AirbrushEffectSettings{}.effect_size_px == 10,
              "native dual-unit defaults");
        for (int depth : {32, 64}) {
            for (int radius : {0, 1, 2, 7, 30})
                for (Rect work : {Rect{0, 0, 17, 12}, Rect{0, 0, 1, 1}, Rect{7, 5, 2, 3}, Rect{16, 11, 1, 1},
                                  Rect{-8, -9, 11, 12}}) {
                    auto data = fixture(17, 12, depth);
                    paint(*data.active_plane()->raster);
                    const auto source = *data.active_plane()->raster, expected = oracle(source, radius, work);
                    auto settings = AirbrushEffectSettings{};
                    settings.effect_size_px = radius;
                    const auto result = apply_airbrush_effect(data, settings, false, work);
                    check(result.handled && !result.cancelled && result.error.empty(), "normal kernel admitted");
                    check(data.active_plane()->raster->same_pixels(expected),
                          "streaming kernel matches independent square oracle at edges and large radius");
                    check(result.performed == (result.changed_pixels != 0), "performed reports actual changes");
                }
            {
                auto data = fixture(3, 1, depth);
                auto& image = *data.active_plane()->raster;
                const auto red = depth == 32 ? Pixel::rgba8(255, 0, 0, 1) : Pixel{65535, 0, 0, 1};
                const auto blue = Pixel{0, 0, 65535, 65535};
                image.set_pixel(0, 0, red);
                image.set_pixel(1, 0, blue);
                AirbrushEffectSettings settings;
                settings.effect_size_px = 1;
                const auto result = apply_airbrush_effect(data, settings, false, Rect{1, 0, 1, 1});
                const auto pixel = data.active_plane()->raster->pixel(1, 0);
                const auto channel = depth == 32 ? std::uint16_t(127 * 257) : std::uint16_t(32767);
                const auto alpha = depth == 32 ? std::uint16_t(85 * 257) : std::uint16_t(21845);
                check(pixel == Pixel{channel, 0, channel, alpha},
                      "RGB is count weighted while accepted transparent samples dilute alpha");
                check(result.dirty == Rect{1, 0, 1, 1} && result.changed_pixels == 1,
                      "publication stays inside pre-halo Q");
                check(data.active_plane()->raster->pixel(0, 0) == red &&
                          data.active_plane()->raster->pixel(2, 0) == Pixel{},
                      "halo pixels contribute without being published");
            }
            {
                auto data = fixture(11, 9, depth);
                paint(*data.active_plane()->raster);
                data.layers[0].common.x = 30;
                data.layers[0].common.y = -7;
                data.active_plane()->common.x = 500;
                auto bits = std::make_shared<BinaryMask>(13, 12);
                for (int y = 1; y <= 6; ++y)
                    for (int x = 0; x <= 7; ++x)
                        if ((x + y) % 3)
                            bits->set(x, y);
                RegionSelection region{SelectionLayerState::Mask, {0, 1, 8, 6}, {32, -6}, bits, {13, 12}};
                const auto selection = project_selection(region, {30, -7}, 11, 9);
                const auto source = *data.active_plane()->raster;
                AirbrushEffectSettings settings;
                settings.effect_size_px = 3;
                const auto expected = oracle(source, 3, {0, 0, 11, 9}, selection);
                const auto result = apply_airbrush_effect(data, settings, false, {}, selection);
                check(result.performed && data.active_plane()->raster->same_pixels(expected),
                      "translated selection mask gates centers and source samples without bounding-box substitution");
                check(result.dirty == selection->extent({0, 0, 11, 9}),
                      "tight accepted Q uses translated selection extent and remains owner local");
                auto empty = project_selection(
                    RegionSelection{
                        SelectionLayerState::Mask, {0, 0, 11, 9}, {}, std::make_shared<BinaryMask>(11, 9), {11, 9}},
                    {}, 11, 9);
                const auto before = data;
                const auto bytes = atomic_bytes(data);
                const auto no_op = apply_airbrush_effect(data, settings, false, {}, empty);
                check(no_op.handled && !no_op.performed && !no_op.changed_pixels && no_op.dirty == Rect{},
                      "all-zero selection is a handled no-op");
                unchanged(data, before, bytes);
            }
            for (int count : {250, 251}) {
                auto data = fixture(count, 1, depth);
                auto& image = *data.active_plane()->raster;
                for (int x = 0; x < count; ++x)
                    image.set_pixel(
                        x, 0, depth == 32 ? Pixel::rgba8(x, 27, 83) : Pixel{std::uint16_t(x + 1), 12345, 45678, 65535});
                const auto source = image, expected = oracle(source, 7, {0, 0, count, 1});
                AirbrushEffectSettings settings;
                settings.effect_size_px = 7;
                const auto result = apply_airbrush_effect(data, settings, false);
                check(result.performed && data.active_plane()->raster->same_pixels(expected),
                      "250-class and 251-class normal paths share exact formula");
            }
            for (auto state : {SelectionLayerState::Rectangle, SelectionLayerState::FullPlane}) {
                auto data = fixture(9, 7, depth);
                paint(*data.active_plane()->raster);
                RegionSelection region{state,
                                       {2, 1, 4, 4},
                                       state == SelectionLayerState::FullPlane ? std::array<int, 2>{1, -1}
                                                                               : std::array<int, 2>{},
                                       {},
                                       {9, 7}};
                const auto selection = project_selection(region, {}, 9, 7);
                const auto source = *data.active_plane()->raster;
                AirbrushEffectSettings settings;
                settings.effect_size_px = 3;
                const Rect work{3, 2, 2, 2};
                const auto expected = oracle(source, 3, work, selection);
                const auto result = apply_airbrush_effect(data, settings, false, work, selection);
                check(result.performed && data.active_plane()->raster->same_pixels(expected),
                      "active rectangle/full-plane coverage filters source halo as well as destination centers");
                check(result.dirty == work, "explicit work remains Q while active coverage clips sampled halo");
            }
            {
                auto data = fixture(9, 7, depth);
                paint(*data.active_plane()->raster);
                data.active_plane()->raster->set_pixel(4, 3, Pixel::rgba8(230, 10, 170));
                const auto before = data;
                const auto bytes = atomic_bytes(data);
                const auto selection = project_selection(rectangle_selection({4, 3, 1, 1}), {}, 9, 7);
                const auto result = apply_airbrush_effect(data, {}, false, {}, selection);
                check(result.handled && !result.performed && !result.changed_pixels,
                      "one-pixel rectangle prevents differently colored source halo from changing selected pixel");
                unchanged(data, before, bytes);
            }
            {
                auto data = fixture(260, 2, depth);
                auto& image = *data.active_plane()->raster;
                image.set_pixel(255, 0, {10001, 20002, 30003, 65535});
                image.set_pixel(256, 1, {40004, 50005, 60006, 32123});
                auto expected = oracle(image, 2, {254, 0, 4, 2});
                AirbrushEffectSettings settings;
                settings.effect_size_px = 2;
                const auto result = apply_airbrush_effect(data, settings, false, Rect{254, 0, 4, 2});
                check(result.performed && data.active_plane()->raster->same_pixels(expected),
                      "tile boundary neighborhood reads immutable source");
            }
            {
                auto data = fixture(7, 5, depth, 254);
                paint(*data.active_plane()->raster);
                const auto original = data;
                AirbrushEffectSettings settings;
                settings.effect_size_mm = .151;
                settings.effect_size_px = 2;
                apply_airbrush_effect(data, settings, true);
                auto px = original;
                apply_airbrush_effect(px, settings, false);
                check(data.active_plane()->raster->same_pixels(*px.active_plane()->raster),
                      "physical unit conversion rounds 1.51 to 2 rather than truncating");
                settings.effect_size_mm = .15;
                settings.effect_size_px = 1;
                data = original;
                px = original;
                apply_airbrush_effect(data, settings, true);
                apply_airbrush_effect(px, settings, false);
                check(data.active_plane()->raster->same_pixels(*px.active_plane()->raster),
                      "physical half ties use recovered rounding toward zero");
            }
            {
                auto data = fixture(12, 9, depth);
                paint(*data.active_plane()->raster);
                Document document(data);
                const auto before = document.data;
                const auto expected = oracle(*before.active_plane()->raster, 1, {0, 0, 12, 9});
                AirbrushEffectSettings settings;
                settings.effect_size_px = 1;
                const auto result = apply_airbrush_effect(document.data, settings, false);
                if (result.performed)
                    document.commit(before, "Airbrush Effect", HistorySelection::PreserveCurrent);
                check(document.modified() && document.can_undo(), "caller publishes one content history item");
                document.undo();
                check(!document.modified() &&
                          document.data.active_plane()->raster->same_pixels(*before.active_plane()->raster),
                      "Undo restores original source");
                document.redo();
                check(document.modified() && document.data.active_plane()->raster->same_pixels(expected),
                      "Redo restores effect result");
                const auto cel = encode_cel(document.data);
                const auto reopened = decode_cel(cel);
                check(reopened.active_plane()->raster->same_pixels(expected),
                      "CEL save/reopen retains exact raster effect values");
                auto blank = Document(fixture(4, 4, depth));
                const auto baseline = blank.data;
                const auto no_op = apply_airbrush_effect(blank.data, settings, false);
                if (no_op.performed)
                    blank.commit(baseline, "Airbrush Effect");
                check(no_op.handled && !no_op.performed && !blank.can_undo() && !blank.modified(),
                      "transparent no-op creates no history or dirty state");
            }
        }
        {
            AirbrushEffectSettings settings;
            settings.effect_size_px = 1;
            auto packed = fixture(2, 1);
            packed.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(128, 128, 128, 128));
            packed.active_plane()->raster->set_pixel(1, 0, Pixel::rgba8(129, 129, 129, 129));
            apply_airbrush_effect(packed, settings, false);
            check(packed.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(129, 129, 129, 129),
                  "packed32 writer takes high bytes of 33024 rather than dividing by 257");
            auto native = fixture(2, 1, 64);
            native.active_plane()->raster->set_pixel(0, 0, {0x1201, 0x3403, 0x5605, 0x7807});
            native.active_plane()->raster->set_pixel(1, 0, {0x1202, 0x3404, 0x5606, 0x7808});
            apply_airbrush_effect(native, settings, false);
            check(native.active_plane()->raster->pixel(0, 0) == Pixel{0x1201, 0x3403, 0x5605, 0x7807},
                  "native64 writer preserves exact lower channel bytes");
            auto zero = fixture(1, 1, 64);
            zero.active_plane()->raster->set_pixel(0, 0, {17, 29, 43, 0});
            settings.effect_size_px = 0;
            const auto result = apply_airbrush_effect(zero, settings, false);
            check(result.performed && zero.active_plane()->raster->pixel(0, 0) == Pixel{},
                  "menu radius zero still applies transparent P0 white kernel semantics");
        }
        {
            auto base = fixture(9, 7);
            paint(*base.active_plane()->raster);
            {
                auto data = base;
                auto sibling = *data.active_plane();
                sibling.pixels_changed = false;
                sibling.raster->tiles.begin()->second = std::make_shared<Bytes>(1);
                data.layers[0].planes.push_back(sibling);
                data.layers.push_back(base.layers[0]);
                const auto extra_tile = sibling.raster->tiles.begin()->second;
                const auto other_layer = *data.layers[1].planes[0].raster;
                const auto result = apply_airbrush_effect(data, {}, false);
                check(result.performed && data.layers[0].planes[1].raster->tiles.begin()->second == extra_tile &&
                          !data.layers[0].planes[1].pixels_changed &&
                          data.layers[1].planes[0].raster->same_pixels(other_layer),
                      "only current layer/plane participates; malformed sibling and other layer remain untouched");
            }
            for (int invalid = 0; invalid < 22; ++invalid) {
                auto data = base;
                auto& layer = data.layers[0];
                auto& plane = *data.active_plane();
                switch (invalid) {
                case 0:
                    layer.opaque = true;
                    break;
                case 1:
                    plane.opaque = true;
                    break;
                case 2:
                    layer.family = 0x22100000;
                    break;
                case 3:
                    plane.family = 0x22210001;
                    break;
                case 4:
                    plane.common.opacity_mode = 5;
                    break;
                case 5:
                    plane.common.opacity_mode = 4;
                    break;
                case 6:
                    layer.common.flags[1] = 0;
                    break;
                case 7:
                    plane.common.flags[1] = 0;
                    break;
                case 8:
                    layer.common.flags[2] = 0;
                    break;
                case 9:
                    plane.common.flags[2] = 0;
                    break;
                case 10:
                    plane.raster->depth = 16;
                    break;
                case 11:
                    plane.raster->resolution = 72;
                    break;
                case 12:
                    plane.common.resolution = 72;
                    break;
                case 13:
                    layer.common.resolution = 72;
                    break;
                case 14:
                    data.base.dpi = 72;
                    break;
                case 15:
                    plane.raster->color_order = 4;
                    break;
                case 16:
                    plane.raster->tiles.begin()->second.reset();
                    break;
                case 17:
                    plane.raster->tiles.begin()->second = std::make_shared<Bytes>(1);
                    break;
                case 18:
                    plane.raster->tiles.emplace(TileCoord{-1, 0}, std::make_shared<Bytes>(plane.raster->tile_bytes()));
                    break;
                case 19:
                    plane.common.width = 1;
                    break;
                case 20:
                    plane.common.height = 1;
                    break;
                case 21:
                    plane.common.depth = 64;
                    break;
                }
                const auto before = data;
                check(!can_apply_airbrush_effect(data), "unsupported/invalid target gate");
                const auto result = apply_airbrush_effect(data, {}, false);
                check(!result.handled && !result.performed && !result.error.empty() &&
                          data.active_plane()->raster->tiles == before.active_plane()->raster->tiles &&
                          !data.active_plane()->pixels_changed,
                      "target rejection is atomic");
            }
            auto missing = base;
            missing.current_layer = -1;
            check(!can_apply_airbrush_effect(missing), "missing current layer rejected");
            missing = base;
            missing.layers[0].current_plane = 99;
            check(!can_apply_airbrush_effect(missing), "missing current plane rejected");
            for (int invalid = 0; invalid < 6; ++invalid) {
                auto data = base;
                const auto before = data;
                const auto bytes = atomic_bytes(data);
                AirbrushEffectSettings settings;
                bool mm = invalid < 4;
                if (invalid == 0)
                    settings.effect_size_mm = std::numeric_limits<double>::quiet_NaN();
                if (invalid == 1)
                    settings.effect_size_mm = std::numeric_limits<double>::infinity();
                if (invalid == 2)
                    settings.effect_size_mm = -.1;
                if (invalid == 3)
                    settings.effect_size_mm = 1e200;
                if (invalid == 4)
                    settings.effect_size_px = -1;
                if (invalid == 5)
                    settings.effect_size_px = std::numeric_limits<std::int32_t>::max();
                const auto result = apply_airbrush_effect(data, settings, mm);
                check(!result.handled && !result.error.empty(), "invalid/nonfinite radii rejected");
                unchanged(data, before, bytes);
            }
            auto data = base;
            const auto bytes = atomic_bytes(data);
            auto result = apply_airbrush_effect(data, {}, false, Rect{0, 0, -1, 5});
            check(!result.handled, "negative work framing rejected");
            unchanged(data, base, bytes);
            result = apply_airbrush_effect(data, {}, false, Rect{100, 100, 2, 2});
            check(result.handled && !result.performed, "off-image work is handled no-op");
            unchanged(data, base, bytes);
            std::stop_source stop;
            stop.request_stop();
            result = apply_airbrush_effect(data, {}, false, {}, {}, stop.get_token());
            check(result.handled && result.cancelled && !result.changed_pixels && result.dirty == Rect{},
                  "pre-cancel is atomic");
            unchanged(data, base, bytes);
            for (long allocation = 0; allocation < 5; ++allocation) {
                data = base;
                std::stop_source during;
                allocation_stop = &during;
                stop_after = allocation;
                result = apply_airbrush_effect(data, {}, false, {}, {}, during.get_token());
                stop_after = -1;
                allocation_stop = nullptr;
                if (during.stop_requested()) {
                    check(result.cancelled && !result.performed,
                          "cancellation during staging discards detached writes");
                    unchanged(data, base, bytes);
                }
            }
            bool succeeded{};
            int faults{};
            for (long allocation = 0; allocation < 25 && !succeeded; ++allocation) {
                data = base;
                fail_after = allocation;
                try {
                    result = apply_airbrush_effect(data, {}, false);
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    unchanged(data, base, bytes);
                    ++faults;
                    continue;
                }
                fail_after = -1;
                if (result.performed)
                    succeeded = true;
                else {
                    check(!result.handled && !result.error.empty(), "allocation failure is reported");
                    unchanged(data, base, bytes);
                    ++faults;
                }
            }
            check(succeeded && faults >= 4,
                  "allocation sweep covers sums, stage and tile ownership before successful publication");
        }
        {
            auto large = fixture(8192, 8192);
            const auto before = large;
            const auto result = apply_airbrush_effect(large, {}, false);
            check(result.handled && !result.performed && result.error.empty() && !result.changed_pixels,
                  "empty sparse page has no airbrush changes");
            check(modal_detail::data_same(large, before) && large.active_plane()->raster->tiles.empty(),
                  "empty sampling preserves the source and absent tile backing");
            auto image = fixture(2, 1);
            image.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            AirbrushEffectSettings settings;
            settings.effect_size_px = 1000000000;
            check(apply_airbrush_effect(image, settings, false).performed,
                  "large finite radius uses clipped linear work without quadratic neighborhood traversal");
        }
        std::cout << checks << " Airbrush Effect contracts passed\n";
    } catch (const std::exception& error) {
        fail_after = stop_after = -1;
        allocation_stop = nullptr;
        std::cerr << error.what() << '\n';
        return 1;
    }
}
