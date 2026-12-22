#include "retas/line_color.hpp"
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
}  // namespace
int main() {
    using namespace retas;
    try {
        const Pixel requested{0x12ff, 0x34ff, 0x56ff, 0x0100};
        for (const int depth : {32, 64}) {
            Raster raster(600, 2, depth);
            const Pixel opaque = Pixel::rgba8(90, 80, 70),
                        partial = depth == 32 ? Pixel::rgba8(20, 30, 40, 127) : Pixel{123, 456, 789, 0x1234};
            raster.set_pixel(1, 0, opaque);
            raster.set_pixel(2, 0, partial);
            raster.set_pixel(3, 0, Pixel{1000, 2000, 3000, 0});
            const auto transparent = raster.pixel(3, 0);
            const auto tile_count = raster.tiles.size();
            auto result = change_line_color_raster(raster, requested);
            auto expected = depth == 32 ? Pixel::rgba8(0x12, 0x34, 0x56) : requested;
            expected.a = opaque.a;
            check(raster.pixel(1, 0) == expected, "opaque pixels use current RGB and ignore current alpha");
            expected.a = partial.a;
            check(raster.pixel(2, 0) == expected, "partial alpha survives exactly at native depth");
            check(raster.pixel(3, 0) == transparent && raster.tiles.size() == tile_count &&
                      !raster.tiles.contains({1, 0}),
                  "transparent payloads and absent sparse blocks stay unchanged");
            check(result.changed_pixels == 2 && result.dirty.x == 1 && result.dirty.width == 2,
                  "dirty bounds describe actual replacements");
            check(!change_line_color_raster(raster, requested).changed, "same color is a handled no-op");
            Raster white(2, 1, depth);
            white.set_pixel(0, 0, Pixel::rgba8(255, 255, 255));
            const auto white_result = change_line_color_raster(white, requested, 5);
            check(white_result.changed == (depth == 64),
                  "native mode-five white predicate differs between 32 and 64 bits");
        }
        auto data = make_document(4, 3, 64);
        auto& raster = *data.active_plane()->raster;
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 4; ++x)
                raster.set_pixel(x, y, Pixel::rgba8(1, 2, 3));
        BinaryMask selected(4, 3);
        selected.set(1, 1);
        selected.set(3, 1);
        auto result = change_line_color_document(data, requested, Rect{0, 0, 3, 3}, &selected);
        check(result.changed_pixels == 1 && raster.pixel(3, 1) == Pixel::rgba8(1, 2, 3),
              "mask is intersected with bounds, not replaced by its bounding box");
        const auto before = raster;
        BinaryMask invalid(1, 1);
        check(!change_line_color_raster(raster, requested, 1, {}, &invalid).handled && raster.same_pixels(before),
              "bad mask dimensions reject atomically");
        std::stop_source stop;
        stop.request_stop();
        check(change_line_color_raster(raster, requested, 1, {}, nullptr, stop.get_token()).cancelled &&
                  raster.same_pixels(before),
              "cancelled execution preserves target");
        check(!change_line_color_raster(raster, requested, 4).handled && raster.same_pixels(before),
              "alpha-mask mode rejects without changes");
        check(!change_line_color_raster(raster, requested, 1,
                                        Rect{std::numeric_limits<int>::max(), 0, std::numeric_limits<int>::max(), 1})
                   .changed,
              "extreme rectangle arithmetic is clipped without overflow");
        data.active_plane()->common.opacity_mode = 4;
        check(!can_change_line_color(data), "document query excludes mode four");
        data.active_plane()->common.opacity_mode = 1;
        data.active_plane()->family = 0x21100001;
        check(!can_change_line_color(data), "vector planes require a separate native adapter");
        data.active_plane()->family = 0x19999999;
        check(!can_change_line_color(data), "unknown plane families are not admitted by a raster payload alone");
        data.active_plane()->family = 0x10000001;
        data.active_plane()->raster = Raster(4, 3, 8);
        check(can_change_line_color(data), "canonical low-depth planes admit the native no-terminal path");
        result = change_line_color_document(data, requested);
        check(result.handled && !result.performed && !result.changed,
              "low-depth native worker produces no pixels or history");
        for (double ratio : {.5, 1.0, 1.5, 2.0}) {
            auto mixed = make_document(32, 24, 64, 100);
            auto& p = *mixed.active_plane();
            p.common.resolution = 100 * ratio;
            p.raster = Raster(48, 36, 64, 100 * ratio);
            p.raster->set_pixel(10, 10, Pixel::rgba8(1, 2, 3));
            p.raster->set_pixel(11, 10, Pixel::rgba8(1, 2, 3));
            BinaryMask physical(32, 24);
            physical.set(10, 10);
            const auto r = change_line_color_document(mixed, requested, Rect{4, 4, 16, 16}, &physical);
            check(r.handled && r.performed && r.changed_pixels == (ratio == .5 ? 0 : 1),
                  "LCOL mask uses raw target coordinates rather than inverse DPI samples");
            check(r.dirty.x == 4 && r.dirty.y == 4 && r.dirty.width == 16 && r.dirty.height == 16,
                  "LCOL damage retains the full owner work rectangle");
            check(p.raster->pixel(11, 10) == Pixel::rgba8(1, 2, 3),
                  "LCOL physical mask rejects neighboring target pixels");
        }
        auto same = make_document(32, 24, 64, 100);
        same.active_plane()->raster->set_pixel(10, 10, requested);
        const auto same_before = *same.active_plane()->raster;
        result = change_line_color_document(same, requested, Rect{8, 8, 8, 8});
        check(result.performed && !result.changed && same.active_plane()->raster->same_pixels(same_before),
              "same-value allocated LCOL backing still performs without rewriting pixels");
        RegionSelection state;
        state.state = SelectionLayerState::Mask;
        state.bounds = {0, 0, 1, 1};
        auto actual = std::make_shared<BinaryMask>(32, 24);
        actual->set(10, 10);
        state.mask = actual;
        result = change_line_color_document(same, Pixel::rgba8(90, 80, 70), Rect{8, 8, 8, 8}, nullptr, {},
                                            project_selection(state, {0, 0}, 32, 24));
        check(result.performed && result.changed_pixels == 1, "LCOL uses actual physical mask outside logical bounds");
        Raster malformed(2, 1, 32);
        malformed.tiles[{0, 0}] = std::make_shared<Bytes>(1);
        check(!change_line_color_raster(malformed, requested).handled && malformed.tiles.at({0, 0})->size() == 1,
              "malformed tiles reject before mutation");
        Document doc(make_document(2, 1, 64));
        doc.data.active_plane()->raster->set_pixel(1, 0, Pixel::rgba8(1, 2, 3));
        auto snapshot = doc.data;
        result = change_line_color_document(doc.data, requested);
        if (result.changed)
            doc.commit(std::move(snapshot), "line color");
        check(doc.modified() && doc.can_undo(), "host owns one document transaction");
        doc.undo();
        check(!doc.modified() && doc.data.composite_pixel(1, 0) == Pixel::rgba8(1, 2, 3),
              "one undo restores pixels and saved revision");
        std::cout << checks << " line color contracts passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
