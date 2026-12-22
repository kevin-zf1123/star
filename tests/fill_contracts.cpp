#include "retas/fill.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "../src/canvas/raster/native_offscreen.hpp"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <stop_token>
#include <thread>
#include <new>

namespace staged_tile_cancel {
const retas::RasterTile* original{};
std::stop_source* stop{};
bool fired{};
}  // namespace staged_tile_cancel
void* operator new(std::size_t n) {
    using namespace staged_tile_cancel;
    if (stop && !fired && original && original->use_count() >= 4) {
        fired = true;
        stop->request_stop();
    }
    if (auto p = std::malloc(n ? n : 1))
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
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}

namespace {

int checks{};

void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}

void packed_fill() {
    using namespace retas;
    check(offscreen_detail::color_word(Pixel::rgba8(255, 0, 0), 16) == 0x48ff &&
              offscreen_detail::color_word(Pixel::rgba8(0, 0, 255), 16) == 0x24ff,
          "native Set64 grayscale assigns twice the blue weight to red");
    for (int depth : {1, 8})
        for (int mode : {0, 1, 2}) {
            Raster target(7, 7, depth);
            target.color_order = 0;
            for (int y = 0; y < 7; ++y)
                selection_detail::store_raw_pixel(target, 3, y, depth == 1 ? 1 : 200);
            BucketFillSettings s;
            s.include.mode = static_cast<IncludeFillMode>(mode);
            const auto r = fill_raster(target, {1, 3}, Pixel::rgba8(17, 40, 60), s);
            check(r.handled && r.changed_pixels == 21,
                  "packed Bucket floods only the matching connected component regardless of IncludeFill");
            check(selection_detail::raw_pixel(target, 1, 3) == (depth == 1 ? 1 : 238) &&
                      selection_detail::raw_pixel(target, 5, 3) == 0,
                  "packed Bucket uses bit/nonwhite and inverse-red sinks");
        }
    Raster separated(7, 7, 1);
    separated.color_order = 0;
    selection_detail::store_raw_pixel(separated, 4, 4, 1);
    BucketFillSettings s;
    s.fill_separated = 1;
    auto r = fill_raster(separated, {0, 0}, Pixel::rgba8(255, 255, 255), s);
    check(r.changed_pixels == 1 && selection_detail::raw_pixel(separated, 4, 4) == 0,
          "separated one-bit Bucket fills the admitted extent without seed comparison");
    for (int depth : {1, 8})
        for (bool white : {false, true}) {
            Raster sparse(512, 256, depth);
            sparse.color_order = 0;
            selection_detail::store_raw_pixel(sparse, 0, 0, depth == 1 ? 1 : 200);
            r = fill_raster(sparse, {0, 0}, white ? Pixel::rgba8(255, 255, 255) : Pixel::rgba8(10, 20, 30), s);
            check(
                r.handled && sparse.tiles.size() == 1 && !sparse.tiles.contains({1, 0}) &&
                    selection_detail::raw_pixel(sparse, 300, 0) == 0,
                "nonempty separated packed seed preserves initially absent blocks for both white and nonwhite output");
            Raster empty_seed(512, 256, depth);
            empty_seed.color_order = 0;
            selection_detail::store_raw_pixel(empty_seed, 0, 0, depth == 1 ? 1 : 200);
            r = fill_raster(empty_seed, {300, 0}, Pixel::rgba8(255, 255, 255), s);
            check(r.handled && r.storage_changed && empty_seed.tiles.size() == 2,
                  "empty separated packed seed admits and materializes initially absent blocks");
        }
    for (int depth : {2, 16, 24}) {
        Raster target(7, 7, depth);
        target.color_order = depth == 24 ? 4 : 0;
        r = fill_raster(target, {3, 3}, Pixel::rgba8(10, 20, 30), {});
        check(r.handled && !r.changed && !r.storage_changed && target.tiles.empty(),
              "unsupported native Bucket comparators return a handled no-op");
        BinaryMask request(7, 7);
        for (int y = 2; y < 5; ++y)
            for (int x = 2; x < 5; ++x)
                request.set(x, y);
        CloseFillSettings close;
        close.only_transparent = 0;
        r = close_fill_raster(target, request, {2, 2, 3, 3}, Pixel::rgba8(10, 20, 30), close);
        check(r.handled && !r.changed && r.storage_changed && r.changed_pixels == 0 && target.tiles.size() == 1,
              "packed Close Fill no-write leaf retains native present-zero backing");
        check(selection_detail::raw_pixel(target, 3, 3) == selection_detail::clear_word(depth),
              "Close Fill preserves the native clear storage value on no-write depths");
        const auto present = target.tiles.begin()->second;
        r = close_fill_raster(target, request, {2, 2, 3, 3}, Pixel::rgba8(10, 20, 30), close);
        check(
            r.handled && r.performed && !r.changed && !r.storage_changed && r.dirty == Rect{2, 2, 3, 3} &&
                target.tiles.begin()->second == present,
            "repeated packed Close Fill performs with damage even when its native no-write leaf preserves existing backing");
        std::stop_source stopped;
        stopped.request_stop();
        const auto tile = target.tiles.begin()->second;
        r = close_fill_raster(target, request, {2, 2, 3, 3}, Pixel::rgba8(10, 20, 30), close, 1, nullptr, false, {},
                              stopped.get_token());
        check(r.cancelled && !r.changed && !r.storage_changed && target.tiles.begin()->second == tile,
              "cancelled packed Close Fill preserves backing and publication flags");
    }
    int i = 0;
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster target(7, 7, depth);
        target.color_order = depth == 24 ? 4 : depth < 24 ? 0 : 3;
        const auto occupied = depth == 1    ? 1ull
                              : depth == 2  ? 3ull
                              : depth == 8  ? 255ull
                              : depth == 16 ? 0xffull
                              : depth == 24 ? 0ull
                              : depth == 32 ? 0xff000000ull
                                            : 0xffff000000000000ull;
        selection_detail::store_raw_pixel(target, 3, 2, occupied);
        selection_detail::store_raw_pixel(target, 3, 4, occupied);
        BinaryMask stroke(7, 7);
        stroke.set(3, 3);
        SpreadFillSettings spread;
        spread.effect_choice = 2;
        // WORDs have nonzero low bytes; virtual Set64 selects high bytes.
        const Pixel color{0x1101, 0x2202, 0x3003, 0xffff};
        r = spread_fill_raster(target, stroke, {0, 0, 7, 7}, color, spread, depth == 24 ? 5 : 1);
        const std::array<std::uint64_t, 7> words{1, 3, 224, 0x1fff, 0x112230, 0xff112230, 0xffff110122023003ull};
        check(r.handled && r.changed_pixels == 1 &&
                  selection_detail::raw_pixel(target, 3, 3) == words[std::size_t(i++)],
              "Spread Fill uses the actual seven-depth virtual Set64 leaf");
    }
}

void vertical(retas::Raster& raster, int x, retas::Pixel color) {
    for (int y = 0; y < raster.height; ++y)
        raster.set_pixel(x, y, color);
}

void rectangle(retas::Raster& raster, int left, int top, int right, int bottom, retas::Pixel color, int gap_x = -1) {
    for (int x = left; x <= right; ++x) {
        if (x != gap_x)
            raster.set_pixel(x, top, color);
        raster.set_pixel(x, bottom, color);
    }
    for (int y = top; y <= bottom; ++y) {
        raster.set_pixel(left, y, color);
        raster.set_pixel(right, y, color);
    }
}

void selection_masks() {
    using namespace retas;
    const auto red = Pixel::rgba8(255, 0, 0), green = Pixel::rgba8(0, 255, 0), blue = Pixel::rgba8(0, 0, 255);
    for (int depth : {32, 64}) {
        BinaryMask split(9, 7);
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 9; ++x)
                if (x != 4)
                    split.set(x, y);
        const auto region = combine_selection_mask({}, SelectionCombine::Replace, 9, 7, {0, 0, 9, 7}, split);
        const auto selected = project_selection(region, {}, 9, 7);
        for (bool separated : {false, true}) {
            Raster target(9, 7, depth);
            BucketFillSettings settings;
            settings.fill_separated = separated;
            settings.include.mode = IncludeFillMode::None;
            auto result = fill_raster(target, {1, 3}, red, settings, nullptr, selected);
            check(result.changed_pixels == (separated ? 56 : 28) && target.pixel(4, 3).a == 0 &&
                      (target.pixel(7, 3) == red) == separated,
                  "Bucket mask holes block flood reachability while separated fill covers both selected islands");
            Raster seed_hole(9, 7, depth);
            result = fill_raster(seed_hole, {4, 3}, red, settings, nullptr, selected);
            check(!result.changed && seed_hole.tiles.empty(), "both Bucket paths reject a seed in a selection hole");
        }
        Raster gap(9, 7, depth);
        BucketFillSettings gap_settings;
        gap_settings.close_gap_on = 1;
        gap_settings.close_gap_distance_px = 1;
        gap_settings.include.mode = IncludeFillMode::SpecifiedColors;
        gap_settings.include.enabled[0] = 1;
        vertical(gap, 4, blue);
        const auto gap_result = fill_raster(gap, {1, 3}, red, gap_settings, nullptr, selected);
        check(gap_result.handled && gap.pixel(4, 3) == blue && gap.pixel(7, 3).a == 0,
              "gap closure and IncludeFill support cannot cross a cleared selection column");

        BinaryMask request(7, 7);
        for (int y = 1; y <= 5; ++y)
            for (int x = 1; x <= 5; ++x)
                request.set(x, y);
        BinaryMask hole(7, 7);
        for (int y = 0; y < 7; ++y)
            for (int x = 0; x < 7; ++x)
                if (x != 3 || y != 3)
                    hole.set(x, y);
        auto mask = project_selection(combine_selection_mask({}, SelectionCombine::Replace, 7, 7, {0, 0, 7, 7}, hole),
                                      {}, 7, 7);
        Raster close(7, 7, depth);
        rectangle(close, 1, 1, 5, 5, green);
        CloseFillSettings close_settings;
        auto result = close_fill_raster(close, request, {1, 1, 5, 5}, red, close_settings, 1, nullptr, false, mask);
        check(!result.changed && close.pixel(2, 3).a == 0,
              "CLFL selection cleanup exposes an interior boundary and removes its formerly enclosed component");
        hole.set(3, 3);
        hole.set(0, 3, false);
        mask = project_selection(combine_selection_mask({}, SelectionCombine::Replace, 7, 7, {0, 0, 7, 7}, hole), {}, 7,
                                 7);
        Raster support(7, 7, depth);
        rectangle(support, 1, 1, 5, 5, green);
        support.set_pixel(1, 3, blue);
        support.set_pixel(0, 3, blue);
        close_settings.include.mode = IncludeFillMode::SpecifiedColors;
        close_settings.include.enabled[0] = 1;
        result = close_fill_raster(support, request, {1, 1, 5, 5}, red, close_settings, 1, nullptr, false, mask);
        check(
            result.changed_pixels == 11 && support.pixel(0, 3) == red && !mask->contains(0, 3),
            "CLFL support can regenerate a selection-clear pixel after request cleanup; final hard clipping is incorrect");

        BinaryMask stroke(7, 7);
        stroke.set(3, 3);
        BinaryMask point(7, 7);
        point.set(3, 3);
        const auto single = project_selection(
            combine_selection_mask({}, SelectionCombine::Replace, 7, 7, {3, 3, 1, 1}, point), {}, 7, 7);
        for (bool use_mask : {false, true}) {
            Raster spread(7, 7, depth);
            spread.set_pixel(3, 2, green);
            spread.set_pixel(3, 4, green);
            SpreadFillSettings settings;
            settings.effect_choice = 2;
            const std::optional<RasterSelection> scope =
                use_mask ? single : std::optional<RasterSelection>(Rect{3, 3, 1, 1});
            result = spread_fill_raster(spread, stroke, {0, 0, 7, 7}, red, settings, 1, nullptr, scope);
            check(result.changed_pixels == 1 && spread.pixel(3, 3) == red,
                  "SPFL occupancy includes real neighbors outside a one-pixel rectangular or masked selection");
        }
        point.set(3, 3, false);
        const auto no_bits = project_selection(
            combine_selection_mask({}, SelectionCombine::Replace, 7, 7, {0, 0, 7, 7}, point), {}, 7, 7);
        Raster veto(7, 7, depth);
        veto.set_pixel(3, 2, green);
        veto.set_pixel(3, 4, green);
        SpreadFillSettings settings;
        result = spread_fill_raster(veto, stroke, {0, 0, 7, 7}, red, settings, 1, nullptr, no_bits);
        check(!result.changed && veto.pixel(3, 3).a == 0,
              "SPFL candidate writes require selection coverage even when topology accepts");
    }
    auto document = make_document(5, 5);
    FillSettings settings;
    settings.active_bucket().include.mode = IncludeFillMode::None;
    settings.active_bucket().stop_if_leaked = 1;
    const auto result = fill_document(document, {2, 2}, red, settings, Rect{1, 1, 3, 3});
    check(result.changed_pixels == 9 && !result.leaked && settings.active_bucket().stop_if_leaked == 1,
          "live selected Bucket disables leak-stop without mutating the saved provider");
    Raster lower(5, 5);
    const auto lower_result = fill_raster(lower, {2, 2}, red, settings.active_bucket(), nullptr, Rect{1, 1, 3, 3});
    check(lower_result.leaked && lower_result.changed_pixels < 9,
          "explicit lower Bucket selection retains the supplied leak-stop flag");
}
}  // namespace

int main() {
    using namespace retas;
    try {
        selection_masks();
        packed_fill();
        const auto black = Pixel::rgba8(0, 0, 0);
        const auto blue = Pixel::rgba8(0, 0, 255);
        const auto green = Pixel::rgba8(0, 255, 0);
        const auto red = Pixel::rgba8(255, 0, 0);
        const auto white = Pixel::rgba8(255, 255, 255);
        const auto fixed = fixed_include_colors();
        check(fixed == std::array<Pixel, 3>{blue, green, red},
              "fixed IncludeFill constants retain original B/G/R order");
        // Every editable slot reaches the actual kernels, including slots
        // that used to be compiled-in constants. Keep full 64-bit matching.
        for (int depth : {32, 64})
            for (std::size_t slot = 0; slot < 6; ++slot) {
                const Pixel custom = depth == 64 ? Pixel{1201, 3402, 5603, 65535} : Pixel::rgba8(31, 71, 111);
                BucketFillSettings editable;
                editable.include.enabled[slot] = 1;
                editable.include.color(slot) = custom;
                Raster lines(9, 7, depth), paint(9, 7, depth);
                vertical(lines, 4, custom);
                const auto included = fill_raster(paint, {2, 3}, red, editable, &lines);
                check(included.changed_pixels == 35 && paint.pixel(4, 3) == red && paint.pixel(5, 3).a == 0,
                      "each of six custom slots participates in Bucket specified-color fill");
                editable.include.mode = IncludeFillMode::ExceptSpecifiedColors;
                paint = Raster(9, 7, depth);
                const auto excluded = fill_raster(paint, {2, 3}, red, editable, &lines);
                check(excluded.changed_pixels == 28 && paint.pixel(4, 3).a == 0,
                      "each of six custom slots protects its selected color in Bucket exclusion");
                editable.include.mode = IncludeFillMode::SpecifiedColors;
                editable.include.color(slot) = black;
                paint = Raster(9, 7, depth);
                lines = Raster(9, 7, depth);
                vertical(lines, 4, black);
                fill_raster(paint, {2, 3}, red, editable, &lines);
                check(paint.pixel(4, 3).a == 0, "customizing any slot to black preserves main-line protection");
            }

        FillSettings defaults;
        check(defaults.current_set == 0 && defaults.use_mm_for_tools == 0 &&
                  defaults.bucket_banks[0].include.mode == IncludeFillMode::SpecifiedColors &&
                  defaults.bucket_banks[1].close_gap_distance_mm == 0.5 &&
                  defaults.bucket_banks[1].close_gap_distance_px == 5,
              "slot-7 defaults contain two complete banks");
        check(defaults.close_fill.pen_width_mm == 3.0 && defaults.close_fill.pen_width_px == 30 &&
                  defaults.close_fill.include.mode == IncludeFillMode::None,
              "slot-8 defaults remain independent from bucket banks");
        const SpreadFillSettings spread_defaults;
        check(spread_defaults.pen_width_mm == 3.0 && spread_defaults.pen_width_px == 30 &&
                  spread_defaults.effect_choice == 2 && spread_defaults.drag_closed_area == 0,
              "slot-9 Spread Fill defaults preserve the original provider values");
        bool rejected_mask = false;
        try {
            [[maybe_unused]] BinaryMask invalid(0, 1);
        } catch (const std::invalid_argument&) {
            rejected_mask = true;
        }
        check(rejected_mask, "explicit zero-width masks are rejected");
        rejected_mask = false;
        try {
            [[maybe_unused]] BinaryMask invalid(1, 268435456);
        } catch (const std::invalid_argument&) {
            rejected_mask = true;
        }
        check(rejected_mask, "skinny masks cannot bypass the row-aligned allocation bound");
        defaults.current_set = 1;
        defaults.active_bucket().color_margin = 7;
        check(defaults.bucket_banks[1].color_margin == 7 && defaults.bucket_banks[0].color_margin == 0,
              "active bank mutation does not flatten the two presets");

        // Normal Bucket follows the seed component and treats line evidence
        // as a barrier.  This is the sub_5FAB20 direct-radius-zero contract.
        Raster target(9, 7);
        Raster line(9, 7);
        vertical(line, 4, blue);
        BucketFillSettings bucket;
        bucket.include.mode = IncludeFillMode::None;
        auto result = fill_raster(target, {2, 3}, red, bucket, &line);
        check(result.changed && result.changed_pixels == 28 && !result.leaked,
              "normal bucket fills only the seed-side component");
        check(target.pixel(3, 3) == red && target.pixel(4, 3).a == 0 && target.pixel(5, 3).a == 0,
              "normal bucket preserves the line and the opposite region");

        Raster stale_gap_distance(2, 1);
        BucketFillSettings stale_gap;
        stale_gap.include.mode = IncludeFillMode::None;
        stale_gap.close_gap_on = 0;
        stale_gap.close_gap_distance_px = 999;
        result = fill_raster(stale_gap_distance, {0, 0}, red, stale_gap);
        check(result.changed_pixels == 2, "disabled close-gap ignores an unused stale distance");
        stale_gap.close_gap_on = 1;
        stale_gap_distance = Raster(2, 1);
        result = fill_raster(stale_gap_distance, {0, 0}, red, stale_gap);
        check(!result.handled && !result.changed, "enabled close-gap validates its effective pixel distance");

        Raster quantized_bucket(1, 1);
        quantized_bucket.set_pixel(0, 0, Pixel::rgba8(1, 0, 0));
        const auto bucket_tile = quantized_bucket.tiles.begin()->second;
        BucketFillSettings quantized_bucket_settings;
        quantized_bucket_settings.include.mode = IncludeFillMode::None;
        result = fill_raster(quantized_bucket, {0, 0}, Pixel{258, 0, 0, 65535}, quantized_bucket_settings);
        check(result.handled && !result.changed && result.changed_pixels == 0 && result.dirty.width == 0 &&
                  quantized_bucket.tiles.begin()->second == bucket_tile,
              "32-bit Bucket compares the quantized stored write value");

        // Policy 1 copies selected line hits into the support mask, ORs the
        // first result into that condition, clears the result, and refloods.
        Raster swallowed(9, 7);
        bucket.include.mode = IncludeFillMode::SpecifiedColors;
        bucket.include.enabled[0] = 1;  // exact fixed blue entry
        result = fill_raster(swallowed, {2, 3}, red, bucket, &line);
        check(result.changed_pixels == 35 && swallowed.pixel(4, 3) == red,
              "specified color line is included in the second bucket pass");
        check(swallowed.pixel(5, 3).a == 0, "include pass does not cross from the selected line into unfilled space");
        Raster swallowed64(9, 7, 64);
        Raster line64(9, 7, 64);
        vertical(line64, 4, blue);
        result = fill_raster(swallowed64, {2, 3}, red, bucket, &line64);
        check(result.changed_pixels == 35 && swallowed64.pixel(4, 3) == red && swallowed64.pixel(5, 3).a == 0,
              "64-bit IncludeFill keeps exact fixed-color and support-pass semantics");

        // Policy 2 is the recovered full-colour protected-list miss rule.  It
        // does not use seed equality or tolerance on normal raster Bucket.
        Raster protected_target(9, 7);
        result = fill_raster(protected_target, {2, 3}, red, bucket, &line);
        bucket.include.mode = IncludeFillMode::ExceptSpecifiedColors;
        protected_target = Raster(9, 7);
        result = fill_raster(protected_target, {2, 3}, red, bucket, &line);
        check(result.changed_pixels == 28 && protected_target.pixel(4, 3).a == 0,
              "outside-specified mode makes a listed color a barrier");
        Raster other_line(9, 7);
        vertical(other_line, 4, green);
        Raster excluded_miss(9, 7);
        excluded_miss.set_pixel(7, 3, Pixel::rgba8(210, 80, 20));
        result = fill_raster(excluded_miss, {2, 3}, red, bucket, &other_line);
        check(result.changed_pixels == 63 && excluded_miss.pixel(4, 3) == red && excluded_miss.pixel(7, 3) == red,
              "outside-specified mode accepts list misses independent of sampled seed");

        // Exact opaque black remains main-line evidence even if a custom
        // IncludeFill entry requests black.
        Raster black_line(9, 7);
        vertical(black_line, 4, black);
        Raster guarded(9, 7);
        bucket.include.mode = IncludeFillMode::SpecifiedColors;
        bucket.include.enabled.fill(0);
        bucket.include.enabled[3] = 1;
        bucket.include.custom_colors[0] = black;
        result = fill_raster(guarded, {2, 3}, red, bucket, &black_line);
        check(result.changed_pixels == 28 && guarded.pixel(4, 3).a == 0 && guarded.pixel(5, 3).a == 0,
              "black main line is protected from IncludeFill recoloring");

        // FillSeparated is its own direct scan/write branch: it replaces all
        // matching samples inside the work rect, including disconnected ones.
        Raster separated(8, 3);
        separated.set_pixel(0, 0, red);
        separated.set_pixel(7, 2, red);
        separated.set_pixel(4, 1, Pixel::rgba8(253, 1, 0));
        separated.set_pixel(3, 1, green);
        bucket.fill_separated = 1;
        bucket.color_margin = 2;
        bucket.close_gap_on = 1;
        bucket.stop_if_leaked = 1;
        bucket.include.mode = IncludeFillMode::ExceptSpecifiedColors;
        result = fill_raster(separated, {0, 0}, blue, bucket);
        check(result.changed_pixels == 3 && separated.pixel(7, 2) == blue && separated.pixel(4, 1) == blue &&
                  separated.pixel(3, 1) == green,
              "FillSeparated scans disconnected target matches and ignores bucket-only options");

        Raster separated_line_target(2, 1, 32), separated_line(2, 1, 32);
        separated_line_target.set_pixel(0, 0, red);
        separated_line_target.set_pixel(1, 0, red);
        separated_line.set_pixel(0, 0, black);
        result = fill_raster(separated_line_target, {0, 0}, blue, bucket, &separated_line);
        check(result.changed_pixels == 2 && separated_line_target.pixel(0, 0) == blue &&
                  separated_line_target.pixel(1, 0) == blue && result.dirty.x == 0 && result.dirty.y == 0 &&
                  result.dirty.width == 2 && result.dirty.height == 1,
              "FillSeparated ignores aligned black line evidence entirely");
        auto separated_siblings = make_document(2, 1, 32);
        separated_siblings.layers[0].planes[0].family = 0x12100001;
        auto& separated_paint = *separated_siblings.layers[0].planes[0].raster;
        separated_paint.set_pixel(0, 0, red);
        separated_paint.set_pixel(1, 0, red);
        Plane sibling_line;
        sibling_line.family = 0x11110002;
        sibling_line.raster = separated_line;
        separated_siblings.layers[0].planes.push_back(std::move(sibling_line));
        FillSettings separated_sibling_settings;
        separated_sibling_settings.active_bucket() = bucket;
        result = fill_document(separated_siblings, {0, 0}, blue, separated_sibling_settings);
        check(result.changed_pixels == 2 && separated_siblings.layers[0].planes[0].raster->pixel(0, 0) == blue &&
                  separated_siblings.layers[0].planes[0].raster->pixel(1, 0) == blue,
              "FillSeparated ignores a document paint plane's sibling line evidence");

        // StopIfLeaked is set by the recovered horizontal active-edge check.
        Raster leak(10, 3);
        bucket = {};
        bucket.include.mode = IncludeFillMode::None;
        bucket.stop_if_leaked = 1;
        result = fill_raster(leak, {5, 1}, red, bucket);
        check(result.leaked && result.changed_pixels == 20 && leak.pixel(5, 0).a == 0 && leak.pixel(5, 1) == red &&
                  leak.pixel(5, 2) == red,
              "horizontal leak follows descriptor-order detection and retains solved rows");

        Raster selected(10, 10);
        bucket.stop_if_leaked = 0;
        result = fill_raster(selected, {3, 3}, red, bucket, nullptr, Rect{2, 2, 4, 4});
        check(result.changed_pixels == 16 && result.dirty.x == 2 && result.dirty.y == 2 && result.dirty.width == 4 &&
                  result.dirty.height == 4 && selected.pixel(1, 2).a == 0,
              "selection bounds constrain bucket solving and dirty export");

        Raster cancelled(300, 300);
        const Raster before_cancel = cancelled;
        std::stop_source cancel;
        cancel.request_stop();
        result = fill_raster(cancelled, {10, 10}, red, bucket, nullptr, {}, cancel.get_token());
        check(result.cancelled && !result.changed && cancelled.same_pixels(before_cancel),
              "pre-cancelled fill leaves pixels and sparse storage unchanged");
        check(cancelled.tiles.empty() && before_cancel.tiles.empty(),
              "pre-cancelled fill preserves sparse tile topology");

        Raster cancelled_during_write(2048, 2048);
        cancelled_during_write.set_pixel(0, 0, red);
        const auto original_tile = cancelled_during_write.tiles.begin()->second;
        std::stop_source write_cancel;
        // Once the target, witness, source and output all share this tile,
        // the next allocation belongs to staged writeback. Both a planar
        // edit and a native byte-backed edit must still roll back here.
        staged_tile_cancel::original = &original_tile;
        staged_tile_cancel::stop = &write_cancel;
        staged_tile_cancel::fired = false;
        result = fill_raster(cancelled_during_write, {1024, 1024}, blue, bucket, nullptr, {}, write_cancel.get_token());
        staged_tile_cancel::stop = nullptr;
        staged_tile_cancel::original = nullptr;
        check(staged_tile_cancel::fired && write_cancel.stop_requested(),
              "staged output allocation requests cancellation");
        check(result.cancelled && !result.changed && result.changed_pixels == 0 && result.dirty.width == 0 &&
                  cancelled_during_write.tiles.size() == 1 &&
                  cancelled_during_write.tiles.begin()->second == original_tile &&
                  cancelled_during_write.pixel(0, 0) == red && cancelled_during_write.pixel(1024, 1024).a == 0,
              "cancellation during staged writeback preserves pixels and tile ownership");

        // Separated fill consumes only its direct scan fields. Invalid values
        // in dead normal-bucket fields and an unavailable light-line source do
        // not reject this independent branch.
        Raster separated_dead_fields(2, 1);
        separated_dead_fields.set_pixel(0, 0, red);
        separated_dead_fields.set_pixel(1, 0, red);
        BucketFillSettings separated_settings;
        separated_settings.fill_separated = 1;
        separated_settings.include.mode = static_cast<IncludeFillMode>(99);
        separated_settings.close_gap_distance_px = 999;
        separated_settings.use_light_line = 1;
        result = fill_raster(separated_dead_fields, {0, 0}, blue, separated_settings);
        check(result.handled && result.changed_pixels == 2,
              "FillSeparated ignores include, close-gap, and light-line fields");
        Raster separated_light_color(2, 1);
        separated_light_color.set_pixel(0, 0, red);
        separated_light_color.set_pixel(1, 0, red);
        Raster separated_color_reference(2, 1);
        separated_color_reference.set_pixel(0, 0, green);
        separated_settings.use_light_color = 1;
        FillReferences separated_references;
        separated_references.light_color = FillReference{&separated_color_reference};
        result = fill_raster(separated_light_color, {0, 0}, blue, separated_settings, nullptr, {}, std::stop_token{},
                             separated_references);
        check(result.changed_pixels == 2 && separated_light_color.pixel(1, 0) == green,
              "FillSeparated samples LightColor before its direct scan branch");

        // Baseline RGBA comparison preserves hidden RGB. The mode-5
        // transparent/white equivalence is 32-bit only.
        Raster hidden_rgb(2, 1);
        hidden_rgb.set_pixel(0, 0, Pixel{65535, 65535, 65535, 0});
        hidden_rgb.set_pixel(1, 0, Pixel{65535, 0, 0, 0});
        BucketFillSettings exact_bucket;
        exact_bucket.include.mode = IncludeFillMode::None;
        result = fill_raster(hidden_rgb, {0, 0}, green, exact_bucket);
        check(result.changed_pixels == 1 && hidden_rgb.pixel(1, 0).a == 0,
              "ordinary RGBA fill does not collapse transparent hidden RGB");
        auto white_keyed32 = make_document(2, 1, 32);
        auto& keyed32 = *white_keyed32.layers[0].planes[0].raster;
        white_keyed32.layers[0].planes[0].common.opacity_mode = 5;
        keyed32.set_pixel(0, 0, Pixel{65535, 65535, 65535, 0});
        keyed32.set_pixel(1, 0, Pixel{65535, 0, 0, 0});
        FillSettings keyed_settings;
        keyed_settings.active_bucket().include.mode = IncludeFillMode::None;
        result = fill_document(white_keyed32, {0, 0}, green, keyed_settings);
        check(result.changed_pixels == 2, "32-bit mode 5 joins transparent and white-family samples");
        auto white_keyed64 = make_document(2, 1, 64);
        auto& keyed64 = *white_keyed64.layers[0].planes[0].raster;
        white_keyed64.layers[0].planes[0].common.opacity_mode = 5;
        keyed64.set_pixel(0, 0, Pixel{65535, 65535, 65535, 0});
        keyed64.set_pixel(1, 0, Pixel{65535, 0, 0, 0});
        result = fill_document(white_keyed64, {0, 0}, green, keyed_settings);
        check(result.changed_pixels == 1 && keyed64.pixel(1, 0).a == 0,
              "64-bit mode 5 retains exact full-color comparison");

        // Plane mode 4 compares the alpha/coverage scalar and writes only the
        // weighted luma lane, preserving stored RGB payloads.
        auto scalar_document = make_document(3, 1, 32);
        auto& scalar_plane = scalar_document.layers[0].planes[0];
        scalar_plane.common.opacity_mode = 4;
        auto& scalar = *scalar_plane.raster;
        const auto scalar_a = Pixel::rgba8(10, 20, 30, 100);
        const auto scalar_b = Pixel::rgba8(70, 60, 50, 100);
        scalar.set_pixel(0, 0, scalar_a);
        scalar.set_pixel(1, 0, scalar_b);
        scalar.set_pixel(2, 0, Pixel::rgba8(0, 0, 0, 200));
        result = fill_document(scalar_document, {0, 0}, red, keyed_settings);
        const auto expected_luma = std::uint16_t(
            (std::uint64_t(red.g) * 0x258B + std::uint64_t(red.b) * 0x0754 + std::uint64_t(red.r) * 0x1321) >> 14);
        check(result.changed_pixels == 2 && scalar.pixel(0, 0).r == scalar_a.r && scalar.pixel(1, 0).g == scalar_b.g &&
                  scalar.pixel(0, 0).a / 257 == expected_luma / 257 &&
                  scalar.pixel(2, 0).a == Pixel::rgba8(0, 0, 0, 200).a,
              "mode-4 bucket uses scalar comparison and luma-lane writeback");

        auto guarded_scalar_bucket = make_document(2, 1, 32);
        guarded_scalar_bucket.layers[0].family = 0x11001000;
        auto& guarded_scalar_plane = guarded_scalar_bucket.layers[0].planes[0];
        guarded_scalar_plane.family = 0x12100001;
        guarded_scalar_plane.common.opacity_mode = 4;
        guarded_scalar_plane.raster->set_pixel(0, 0, black);
        guarded_scalar_plane.raster->set_pixel(1, 0, white);
        result = fill_document(guarded_scalar_bucket, {0, 0}, green, keyed_settings);
        check(!result.changed && guarded_scalar_plane.raster->pixel(0, 0) == black &&
                  guarded_scalar_plane.raster->pixel(1, 0) == white,
              "mode-4 normal bucket rejects an exact-black structural seed");

        // The structural black stop is the exact layer/plane family pair and
        // applies before normal, exclusion-list, and separated comparisons.
        auto black_guard_document = make_document(3, 1);
        auto& guarded_layer = black_guard_document.layers[0];
        guarded_layer.family = 0x11001000;
        auto& guarded_plane = guarded_layer.planes[0];
        guarded_plane.family = 0x12100001;
        guarded_plane.raster->set_pixel(1, 0, black);
        FillSettings black_guard_settings;
        black_guard_settings.active_bucket().include.mode = IncludeFillMode::ExceptSpecifiedColors;
        result = fill_document(black_guard_document, {0, 0}, red, black_guard_settings);
        check(result.changed_pixels == 1 && guarded_plane.raster->pixel(1, 0) == black,
              "structural black guard precedes protected-list exclusion");
        black_guard_settings.active_bucket().fill_separated = 1;
        result = fill_document(black_guard_document, {1, 0}, blue, black_guard_settings);
        check(!result.changed && guarded_plane.raster->pixel(1, 0) == black,
              "structural black seed rejects separated fill");
        guarded_plane.raster->set_pixel(2, 0, Pixel::rgba8(1, 1, 1));
        black_guard_settings.active_bucket().color_margin = 5;
        result = fill_document(black_guard_document, {1, 0}, blue, black_guard_settings);
        check(!result.changed && guarded_plane.raster->pixel(2, 0) == Pixel::rgba8(1, 1, 1),
              "separated black seed aborts before tolerance scanning");

        auto black64_document = make_document(1, 1, 64);
        black64_document.layers[0].family = 0x11001000;
        auto& black64_plane = black64_document.layers[0].planes[0];
        black64_plane.family = 0x12100001;
        black64_plane.raster->set_pixel(0, 0, black);
        FillSettings black64_settings;
        black64_settings.active_bucket().include.mode = IncludeFillMode::None;
        result = fill_document(black64_document, {0, 0}, red, black64_settings);
        check(result.changed_pixels == 1 && black64_plane.raster->pixel(0, 0) == red,
              "structural exact-black guard does not extend to 64-bit targets");

        auto separated_scalar_document = make_document(2, 1, 32);
        separated_scalar_document.layers[0].family = 0x11001000;
        auto& separated_scalar_plane = separated_scalar_document.layers[0].planes[0];
        separated_scalar_plane.family = 0x12100001;
        separated_scalar_plane.common.opacity_mode = 4;
        separated_scalar_plane.raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 0, 80));
        separated_scalar_plane.raster->set_pixel(1, 0, Pixel::rgba8(200, 100, 50, 80));
        FillSettings separated_scalar_settings;
        separated_scalar_settings.use_mm_for_tools = 1;
        separated_scalar_settings.active_bucket().fill_separated = 1;
        separated_scalar_settings.active_bucket().close_gap_on = 1;
        separated_scalar_settings.active_bucket().close_gap_distance_mm = std::numeric_limits<double>::quiet_NaN();
        separated_scalar_settings.active_bucket().include.mode = static_cast<IncludeFillMode>(99);
        result = fill_document(separated_scalar_document, {0, 0}, green, separated_scalar_settings);
        check(result.changed_pixels == 2 && separated_scalar_plane.raster->pixel(0, 0).r == 0 &&
                  separated_scalar_plane.raster->pixel(1, 0).r == Pixel::rgba8(200, 100, 50, 80).r,
              "FillSeparated mode 4 compares coverage and preserves RGB");

        Raster missing_reference(4, 4);
        BucketFillSettings referenced_bucket;
        referenced_bucket.include.mode = IncludeFillMode::None;
        referenced_bucket.use_light_line = 1;
        result = fill_raster(missing_reference, {1, 1}, red, referenced_bucket);
        check(result.handled && result.changed_pixels == 16 && missing_reference.pixel(1, 1) == red,
              "missing optional light-line falls back to the ordinary boundary set");
        Raster light_boundary(4, 4);
        vertical(light_boundary, 2, black);
        FillReferences references;
        references.light_line = FillReference{&light_boundary};
        Raster referenced_line_fill(4, 4);
        result = fill_raster(referenced_line_fill, {1, 1}, red, referenced_bucket, nullptr, {}, std::stop_token{},
                             references);
        check(result.changed_pixels == 8 && referenced_line_fill.pixel(2, 1).a == 0 &&
                  referenced_line_fill.pixel(3, 1).a == 0,
              "aligned light-line evidence participates in raster boundary classification");
        Raster light_color(4, 4);
        light_color.set_pixel(1, 1, green);
        Raster sampled_fill(4, 4);
        referenced_bucket.use_light_line = 0;
        referenced_bucket.use_light_color = 1;
        references = {};
        references.light_color = FillReference{&light_color};
        result = fill_raster(sampled_fill, {1, 1}, red, referenced_bucket, nullptr, {}, std::stop_token{}, references);
        check(result.changed_pixels == 16 && sampled_fill.pixel(0, 0) == green,
              "light-color option samples the aligned reference before writeback");
        Raster missing_light_color(4, 4);
        references = {};
        result = fill_raster(missing_light_color, {1, 1}, red, referenced_bucket, nullptr, {}, std::stop_token{},
                             references);
        check(result.changed_pixels == 16 && missing_light_color.pixel(0, 0) == red,
              "missing optional light-color falls back to the foreground color");
        Raster out_of_bounds_light_color(4, 4);
        references.light_color = FillReference{&light_color, {1.0, 0.0, 100.0, 0.0, 1.0, 100.0}};
        result = fill_raster(out_of_bounds_light_color, {1, 1}, red, referenced_bucket, nullptr, {}, std::stop_token{},
                             references);
        check(result.changed_pixels == 16 && out_of_bounds_light_color.pixel(0, 0) == red,
              "out-of-bounds light-color sampling keeps the foreground color");

        // Raster siblings share their owner-local coordinate space; even
        // extreme stored plane positions cannot offset or suppress a boundary.
        auto document = make_document(9, 9);
        auto& layer = document.layers.front();
        layer.family = 0x11000800;
        auto& paint = layer.planes.front();
        paint.family = 0x12100001;
        paint.common.opacity_mode = 5;
        paint.common.x = std::numeric_limits<int>::max();
        paint.common.y = std::numeric_limits<int>::min();
        fill_rectangle(*paint.raster, {0, 0, 9, 9}, white);
        Plane main_line;
        main_line.family = 0x11110002;
        main_line.common = paint.common;
        main_line.common.x = std::numeric_limits<int>::min();
        main_line.common.y = std::numeric_limits<int>::max();
        main_line.common.name = ascii("Main line");
        main_line.raster.emplace(9, 9, 32, 144);
        rectangle(*main_line.raster, 2, 2, 6, 6, black);
        const Raster line_before = *main_line.raster;
        layer.planes.push_back(std::move(main_line));
        FillSettings document_settings;
        document_settings.active_bucket().include.mode = IncludeFillMode::None;
        result = fill_document(document, {4, 4}, red, document_settings);
        check(result.changed_pixels == 9 && layer.planes[0].raster->pixel(4, 4) == red &&
                  layer.planes[0].raster->pixel(1, 1) == white && layer.planes[0].raster->pixel(2, 2) == white,
              "white-keyed paint uses the sibling main-line plane as a protected boundary");
        check(layer.planes[1].raster->same_pixels(line_before) && layer.planes[0].pixels_changed,
              "document bucket changes only the active paint plane and marks its payload dirty");
        auto close_document = document;
        fill_rectangle(*close_document.active_plane()->raster, {0, 0, 9, 9}, Pixel{});
        BinaryMask offset_close_request(9, 9);
        for (int y = 1; y < 8; ++y)
            for (int x = 1; x < 8; ++x)
                offset_close_request.set(x, y);
        CloseFillSettings offset_close;
        offset_close.include.mode = IncludeFillMode::None;
        offset_close.only_transparent = 1;
        result = close_fill_document(close_document, offset_close_request, {0, 0, 9, 9}, red, offset_close);
        check(result.changed_pixels == 9 && close_document.active_plane()->raster->pixel(4, 4) == red &&
                  close_document.layers[0].planes[1].raster->same_pixels(line_before),
              "Close Fill companion uses the shared owner origin and retains stored plane coordinates");

        auto vector_document = make_document(4, 4);
        vector_document.layers.front().planes.front().family = 0x22100001;
        vector_document.layers.front().planes.front().raster.reset();
        result = fill_document(vector_document, {1, 1}, red, FillSettings{});
        check(!result.handled && !result.changed && !result.error.empty(),
              "vector target is rejected instead of approximated with a raster flood");
        Raster low_depth(4, 4, 8);
        result = fill_raster(low_depth, {1, 1}, red, BucketFillSettings{});
        check(result.handled && !result.changed && result.storage_changed && low_depth.tiles.size() == 1,
              "eight-bit red Bucket writes inverse-red zero while retaining allocated backing");

        // A single-pixel opening leaks without close-gap.  The documented
        // radius strategy builds an auxiliary perimeter, then grows/peels the
        // accepted component while retaining the real line barrier.
        Raster gap_line(15, 15);
        rectangle(gap_line, 3, 3, 11, 11, black, 7);
        Raster open_fill(15, 15);
        bucket = {};
        bucket.include.mode = IncludeFillMode::None;
        bucket.close_gap_on = 0;
        fill_raster(open_fill, {7, 7}, red, bucket, &gap_line);
        check(open_fill.pixel(0, 0) == red, "open boundary leaks when close-gap is disabled");
        Raster closed_fill(15, 15);
        bucket.close_gap_on = 1;
        bucket.close_gap_distance_px = 3;
        result = fill_raster(closed_fill, {7, 7}, red, bucket, &gap_line);
        check(result.changed && closed_fill.pixel(7, 7) == red && closed_fill.pixel(0, 0).a == 0 &&
                  closed_fill.pixel(7, 1).a == 0,
              "nonzero close-gap radius keeps a one-pixel opening closed");

        const auto gap_document = [&](int gap_width, double plane_resolution, double owner_resolution) {
            auto value = make_document(25, 25, 32, owner_resolution);
            auto& owner = value.layers[0];
            owner.family = 0x11000800;
            owner.common.resolution = owner_resolution;
            auto& paint_plane = owner.planes[0];
            paint_plane.family = 0x12100001;
            paint_plane.common.resolution = plane_resolution;
            paint_plane.raster->resolution = plane_resolution;
            Plane line_plane;
            line_plane.family = 0x11110002;
            line_plane.common = paint_plane.common;
            line_plane.raster.emplace(25, 25, 32, plane_resolution);
            for (int x = 4; x <= 20; ++x) {
                if (x < 10 || x >= 10 + gap_width)
                    line_plane.raster->set_pixel(x, 4, black);
                line_plane.raster->set_pixel(x, 20, black);
            }
            for (int y = 4; y <= 20; ++y) {
                line_plane.raster->set_pixel(4, y, black);
                line_plane.raster->set_pixel(20, y, black);
            }
            owner.planes.push_back(std::move(line_plane));
            return value;
        };

        auto scaled_pixel_gap = gap_document(2, 216.0, 144.0);
        FillSettings scaled_pixel_settings;
        scaled_pixel_settings.use_mm_for_tools = 0;
        scaled_pixel_settings.active_bucket().include.mode = IncludeFillMode::None;
        scaled_pixel_settings.active_bucket().close_gap_on = 1;
        scaled_pixel_settings.active_bucket().close_gap_distance_px = 1;
        scaled_pixel_settings.active_bucket().close_gap_distance_mm = 20.0;
        result = fill_document(scaled_pixel_gap, {12, 12}, red, scaled_pixel_settings);
        check(result.changed && scaled_pixel_gap.layers[0].planes[0].raster->pixel(0, 0).a != 0,
              "pixel-unit Bucket truncates 1.5 owner-scaled pixels to one and leaves the two-pixel gap open");

        auto metric_gap = gap_document(3, 144.0, 144.0);
        FillSettings metric_settings;
        metric_settings.use_mm_for_tools = 1;
        metric_settings.active_bucket().include.mode = IncludeFillMode::None;
        metric_settings.active_bucket().close_gap_on = 1;
        metric_settings.active_bucket().close_gap_distance_px = 0;
        metric_settings.active_bucket().close_gap_distance_mm = 2.5 * 25.4 / 144.0;
        result = fill_document(metric_gap, {12, 12}, red, metric_settings);
        check(result.changed && metric_gap.layers[0].planes[0].raster->pixel(0, 0).a != 0,
              "metric Bucket uses original RT conversion of 2.5 pixels to two and leaves the three-pixel gap open");

        // CLFL consumes a prepared one-bit request mask. A colored boundary
        // component is subtracted and the enclosed transparent component is
        // retained for writeback.
        BinaryMask close_request(7, 7);
        for (int y = 1; y <= 5; ++y)
            for (int x = 1; x <= 5; ++x)
                close_request.set(x, y);
        Raster close_target(7, 7);
        rectangle(close_target, 1, 1, 5, 5, green);
        CloseFillSettings close_settings;
        close_settings.include.mode = IncludeFillMode::None;
        result = close_fill_raster(close_target, close_request, {1, 1, 5, 5}, red, close_settings);
        check(result.changed_pixels == 9 && close_target.pixel(3, 3) == red && close_target.pixel(1, 3) == green &&
                  !result.leaked,
              "CLFL subtracts boundary components and fills the enclosed request");
        BinaryMask quantized_close_request(1, 1);
        quantized_close_request.set(0, 0);
        Raster quantized_close(1, 1);
        quantized_close.set_pixel(0, 0, Pixel::rgba8(1, 0, 0));
        const auto close_tile = quantized_close.tiles.begin()->second;
        result = close_fill_raster(quantized_close, quantized_close_request, {0, 0, 1, 1}, Pixel{258, 0, 0, 65535},
                                   CloseFillSettings{});
        check(result.handled && result.performed && !result.changed && result.changed_pixels == 0 &&
                  result.dirty == Rect{0, 0, 1, 1} && quantized_close.tiles.begin()->second == close_tile,
              "32-bit CLFL records performed damage while retaining an unchanged quantized stored value");
        Raster close_mode_two(7, 7);
        rectangle(close_mode_two, 1, 1, 5, 5, green);
        close_settings.include.mode = IncludeFillMode::ExceptSpecifiedColors;
        close_settings.include.enabled[1] = 1;
        result = close_fill_raster(close_mode_two, close_request, {1, 1, 5, 5}, red, close_settings);
        check(result.changed_pixels == 9 && close_mode_two.pixel(1, 3) == green,
              "CLFL persisted mode 2 follows its original no-list path");

        Raster close_support(7, 7);
        rectangle(close_support, 1, 1, 5, 5, green);
        close_support.set_pixel(1, 3, blue);
        close_settings = {};
        close_settings.include.mode = IncludeFillMode::SpecifiedColors;
        close_settings.include.enabled[0] = 1;
        result = close_fill_raster(close_support, close_request, {1, 1, 5, 5}, red, close_settings);
        check(result.changed_pixels == 10 && close_support.pixel(1, 3) == red,
              "CLFL support pass can extend through a selected color");
        for (int depth : {32, 64})
            for (std::size_t slot = 0; slot < 6; ++slot) {
                const Pixel custom = depth == 64 ? Pixel{1201, 3402, 5603, 65535} : Pixel::rgba8(31, 71, 111);
                Raster editable_close(7, 7, depth);
                rectangle(editable_close, 1, 1, 5, 5, green);
                editable_close.set_pixel(1, 3, custom);
                CloseFillSettings editable;
                editable.include.mode = IncludeFillMode::SpecifiedColors;
                editable.include.enabled[slot] = 1;
                editable.include.color(slot) = custom;
                const auto changed = close_fill_raster(editable_close, close_request, {1, 1, 5, 5}, red, editable);
                check(changed.changed_pixels == 10 && editable_close.pixel(1, 3) == red &&
                          editable_close.pixel(2, 1) == green,
                      "all six custom colors reach Close Fill support without swallowing other boundary colors");
            }

        BinaryMask broad_request(15, 7);
        for (int y = 1; y <= 5; ++y)
            for (int x = 5; x <= 9; ++x)
                broad_request.set(x, y);
        Raster broad_support(15, 7);
        rectangle(broad_support, 5, 1, 9, 5, green);
        for (int x = 0; x <= 5; ++x)
            broad_support.set_pixel(x, 3, blue);
        close_settings.include.mode = IncludeFillMode::SpecifiedColors;
        close_settings.include.enabled.fill(0);
        close_settings.include.enabled[0] = 1;
        result = close_fill_raster(broad_support, broad_request, {5, 1, 5, 5}, red, close_settings);
        check(result.changed && broad_support.pixel(0, 3) == red,
              "CLFL mode-1 support can extend beyond the request scan");

        BinaryMask inverse_request(3, 3);
        for (int y = 0; y < 3; ++y)
            for (int x = 0; x < 3; ++x)
                inverse_request.set(x, y);
        Raster inverse_target(3, 3);
        close_settings = {};
        close_settings.only_transparent = 2;
        result = close_fill_raster(inverse_target, inverse_request, {0, 0, 3, 3}, red, close_settings);
        check(result.changed_pixels == 9 && inverse_target.pixel(1, 1) == red,
              "CLFL normalizes every nonzero OnlyTransparent profile value to enabled");

        Raster opaque_white_mode_one(3, 3);
        fill_rectangle(opaque_white_mode_one, {0, 0, 3, 3}, white);
        close_settings.only_transparent = 1;
        result = close_fill_raster(opaque_white_mode_one, inverse_request, {0, 0, 3, 3}, red, close_settings, 5);
        check(result.changed_pixels == 9, "CLFL mode-5 bulk transparency includes white while seed mode stays strict");
        Raster opaque_white_mode_two(3, 3);
        fill_rectangle(opaque_white_mode_two, {0, 0, 3, 3}, white);
        close_settings.only_transparent = 2;
        result = close_fill_raster(opaque_white_mode_two, inverse_request, {0, 0, 3, 3}, red, close_settings, 5);
        check(result.changed_pixels == 9, "CLFL nonzero raw values share mode-5 bulk and strict seed behavior");

        auto scalar_close_fixture = [&](int depth) {
            Raster image(7, 7, depth);
            for (int x = 1; x <= 5; ++x) {
                image.set_pixel(x, 1, Pixel::rgba8(20, 30, 40, 80));
                image.set_pixel(x, 5, Pixel::rgba8(20, 30, 40, 80));
            }
            for (int y = 1; y <= 5; ++y) {
                image.set_pixel(1, y, Pixel::rgba8(20, 30, 40, 80));
                image.set_pixel(5, y, Pixel::rgba8(20, 30, 40, 80));
            }
            return image;
        };
        close_settings = {};
        close_settings.include.mode = IncludeFillMode::SpecifiedColors;
        auto scalar_close32 = scalar_close_fixture(32);
        result = close_fill_raster(scalar_close32, close_request, {1, 1, 5, 5}, green, close_settings, 4);
        check(result.changed_pixels == 9 && scalar_close32.pixel(3, 3).a != 0 &&
                  scalar_close32.pixel(1, 3).a == Pixel::rgba8(20, 30, 40, 80).a,
              "32-bit scalar CLFL compares coverage and writes luma");
        auto scalar_close64 = scalar_close_fixture(64);
        result = close_fill_raster(scalar_close64, close_request, {1, 1, 5, 5}, green, close_settings, 4);
        check(result.changed_pixels == 9 && scalar_close64.pixel(3, 3).a != 0,
              "64-bit scalar CLFL preserves the scalar worker branch");

        Raster guarded_scalar_close(3, 3);
        fill_rectangle(guarded_scalar_close, {0, 0, 3, 3}, black);
        close_settings = {};
        result = close_fill_raster(guarded_scalar_close, inverse_request, {0, 0, 3, 3}, green, close_settings, 4,
                                   nullptr, true);
        check(!result.changed && guarded_scalar_close.pixel(1, 1) == black,
              "mode-4 CLFL prunes exact black for the structural target pair");

        BinaryMask edge_request(1, 1);
        edge_request.set(0, 0);
        Raster edge_target(1, 1);
        close_settings = {};
        result = close_fill_raster(edge_target, edge_request, {std::numeric_limits<int>::min(), 0, 1, 1}, red,
                                   close_settings);
        check(result.handled && !result.changed, "CLFL safely clips a minimum-integer request rectangle");
        result = close_fill_raster(edge_target, edge_request, {std::numeric_limits<int>::max(), 0, 1, 1}, red,
                                   close_settings);
        check(result.handled && !result.changed, "CLFL safely clips a maximum-integer request rectangle");

        BinaryMask wrong_request(6, 7);
        result = close_fill_raster(close_support, wrong_request, {1, 1, 5, 5}, red, close_settings);
        check(!result.handled && !result.changed, "CLFL rejects a request mask with mismatched geometry");

        // SPFL evaluates the exact 5x5 occupancy truth table against a
        // snapshot. Two opposite occupied neighbors are Medium-only.
        BinaryMask spread_stroke(7, 7);
        spread_stroke.set(3, 3);
        SpreadFillSettings spread_settings;
        spread_settings.effect_choice = 2;
        auto blocked_spread_layer = make_document(7, 7);
        blocked_spread_layer.layers[0].family = 0x40001000;
        blocked_spread_layer.layers[0].planes[0].raster->set_pixel(3, 2, green);
        blocked_spread_layer.layers[0].planes[0].raster->set_pixel(3, 4, green);
        const Raster blocked_layer_before = *blocked_spread_layer.layers[0].planes[0].raster;
        result = spread_fill_document(blocked_spread_layer, spread_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(!result.handled && blocked_spread_layer.layers[0].planes[0].raster->same_pixels(blocked_layer_before),
              "SPFL rejects a host-blocked 0x40000000 layer family");

        auto blocked_spread_plane = make_document(7, 7);
        blocked_spread_plane.layers[0].planes[0].family = 0x20100000;
        blocked_spread_plane.layers[0].planes[0].raster->set_pixel(3, 2, green);
        blocked_spread_plane.layers[0].planes[0].raster->set_pixel(3, 4, green);
        const Raster blocked_plane_before = *blocked_spread_plane.layers[0].planes[0].raster;
        result = spread_fill_document(blocked_spread_plane, spread_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(!result.handled && blocked_spread_plane.layers[0].planes[0].raster->same_pixels(blocked_plane_before),
              "SPFL rejects an unsupported 0x20000000 plane subtype");

        Raster spread_weak(7, 7);
        spread_weak.set_pixel(3, 2, green);  // h
        spread_weak.set_pixel(3, 4, green);  // r
        spread_settings.effect_choice = 1;
        result = spread_fill_raster(spread_weak, spread_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(!result.changed, "SPFL Weak rejects a two-neighbor Medium topology");
        spread_settings.effect_choice = 2;
        result = spread_fill_raster(spread_weak, spread_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(result.changed_pixels == 1 && spread_weak.pixel(3, 3) == red,
              "SPFL Medium accepts the recovered opposite-neighbor pattern");

        Raster zero_sample_spread(7, 7);
        zero_sample_spread.set_pixel(3, 2, green);
        zero_sample_spread.set_pixel(3, 4, green);
        result =
            spread_fill_raster(zero_sample_spread, spread_stroke, {0, 0, 7, 7}, Pixel{65535, 0, 0, 0}, spread_settings);
        check(!result.changed && zero_sample_spread.pixel(3, 3).a == 0,
              "SPFL does not synthesize a session from a zero-coverage press sample");

        BinaryMask strong_stroke(7, 7);
        strong_stroke.set(3, 3);
        auto strong_fixture = [&] {
            Raster image(7, 7);
            for (const auto point :
                 std::array<std::pair<int, int>, 6>{std::pair{2, 1}, std::pair{3, 1}, std::pair{4, 1}, std::pair{2, 4},
                                                    std::pair{3, 4}, std::pair{4, 4}})
                image.set_pixel(point.first, point.second, green);
            return image;
        };
        auto spread_medium = strong_fixture();
        spread_settings.effect_choice = 2;
        result = spread_fill_raster(spread_medium, strong_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(!result.changed, "SPFL Medium rejects a Strong-only recovered pattern");
        auto spread_strong = strong_fixture();
        spread_settings.effect_choice = 3;
        result = spread_fill_raster(spread_strong, strong_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(result.changed_pixels == 1, "SPFL Strong accepts its additional 5x5 pattern set");
        auto spread_invalid = strong_fixture();
        spread_settings.effect_choice = 99;
        result = spread_fill_raster(spread_invalid, strong_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(result.changed_pixels == 1, "SPFL invalid raw choice follows the original non-1/non-2 path");

        BinaryMask snapshot_stroke(9, 7);
        snapshot_stroke.set(3, 3);
        snapshot_stroke.set(4, 3);
        Raster snapshot_target(9, 7);
        for (const auto point : std::array<std::pair<int, int>, 5>{std::pair{3, 2}, std::pair{3, 4}, std::pair{6, 2},
                                                                   std::pair{6, 3}, std::pair{6, 4}})
            snapshot_target.set_pixel(point.first, point.second, green);
        spread_settings.effect_choice = 3;
        result = spread_fill_raster(snapshot_target, snapshot_stroke, {0, 0, 9, 7}, red, spread_settings);
        check(result.changed_pixels == 1 && snapshot_target.pixel(3, 3) == red && snapshot_target.pixel(4, 3).a == 0,
              "SPFL does not feed writes back into the move occupancy snapshot");

        Raster companion_target(7, 7);
        Raster spread_companion(7, 7);
        spread_companion.set_pixel(3, 2, green);
        spread_companion.set_pixel(3, 4, green);
        spread_settings.effect_choice = 2;
        result = spread_fill_raster(companion_target, spread_stroke, {0, 0, 7, 7}, red, spread_settings, 1,
                                    &spread_companion);
        check(result.changed_pixels == 1 && companion_target.pixel(3, 3) == red,
              "SPFL companion-only evidence contributes to occupancy");
        auto spread_document = make_document(7, 7);
        auto& spread_layer = spread_document.layers[0];
        spread_layer.family = 0x11000800;
        spread_layer.planes[0].family = 0x12100001;
        spread_layer.planes[0].common.x = std::numeric_limits<int>::max();
        spread_layer.planes[0].common.y = std::numeric_limits<int>::min();
        auto spread_line = spread_layer.planes[0];
        spread_line.family = 0x11110002;
        spread_line.common.x = std::numeric_limits<int>::min();
        spread_line.common.y = std::numeric_limits<int>::max();
        spread_line.common.opacity_mode = 5;
        spread_line.raster = spread_companion;
        spread_layer.planes.push_back(spread_line);
        result = spread_fill_document(spread_document, spread_stroke, {0, 0, 7, 7}, red, spread_settings);
        check(
            result.changed_pixels == 1 && spread_document.active_plane()->raster->pixel(3, 3) == red &&
                spread_layer.planes[1].raster->same_pixels(spread_companion),
            "Spread Fill reads sibling occupancy at owner-local coordinates despite different stored plane positions");

        Raster same_color_spread(7, 7);
        same_color_spread.set_pixel(3, 3, white);
        same_color_spread.set_pixel(3, 2, green);
        same_color_spread.set_pixel(3, 4, green);
        result = spread_fill_raster(same_color_spread, spread_stroke, {0, 0, 7, 7}, white, spread_settings, 5);
        check(result.handled && !result.changed, "SPFL reports accepted same-value work as a clean handled no-op");

        Raster quantized_spread(7, 7);
        quantized_spread.set_pixel(3, 3, Pixel::rgba8(255, 255, 255, 254));
        quantized_spread.set_pixel(3, 2, green);
        quantized_spread.set_pixel(3, 4, green);
        const auto spread_tile = quantized_spread.tiles.begin()->second;
        result = spread_fill_raster(quantized_spread, spread_stroke, {0, 0, 7, 7},
                                    Pixel{65535, 65535, 65535, std::uint16_t(65278 + 1)}, spread_settings, 5);
        check(result.handled && !result.changed && result.changed_pixels == 0 && result.dirty.width == 0 &&
                  quantized_spread.tiles.begin()->second == spread_tile,
              "32-bit SPFL compares the quantized stored write value");

        std::cout << checks << " fill checks passed (synthetic reverse-contract fixtures).\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAIL after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
