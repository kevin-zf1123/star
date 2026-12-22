#include "retas/selection_color.hpp"
#include "retas/clipboard.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
#include <set>
#include <stdexcept>

namespace {
using Command = retas::SelectionColorCommand;
int checks{};
long fail_after = -1, reenter_after = -1;
bool reentered{};
retas::Document* reentry_document{};
const retas::RegionSelection* reentry_selection{};
std::stop_source* allocation_stop{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
void raw(retas::Raster& raster, int x, int y, std::uint64_t value) {
    auto& tile = raster.tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<retas::Bytes>(raster.tile_bytes(), 0);
    const auto p = std::size_t(y % 256) * 256 + x % 256;
    if (raster.depth < 8) {
        const unsigned shift = 8 - raster.depth - unsigned(p * raster.depth % 8), mask = ((1u << raster.depth) - 1)
                                                                                         << shift;
        (*tile)[p * raster.depth / 8] =
            std::uint8_t(((*tile)[p * raster.depth / 8] & ~mask) | ((value << shift) & mask));
    } else
        for (int i = 0; i < raster.depth / 8; ++i)
            (*tile)[p * (raster.depth / 8) + i] = std::uint8_t(value >> (8 * i));
}
retas::RegionSelection solve(const retas::DocumentData& data, Command command, retas::Pixel reference,
                             const retas::RegionSelection& current = {}, bool add = false) {
    return retas::select_raster_color(data, current, command, reference, add);
}
void bits(const retas::RegionSelection& result, std::initializer_list<bool> expected, int y = 0) {
    int x{};
    for (bool value : expected)
        check((result.mask && result.mask->test(x++, y)) == value, "literal expected mask bits");
}
std::set<std::pair<int, int>> blocks(const retas::RegionSelection& selection) {
    std::set<std::pair<int, int>> result;
    if (selection.mask)
        for (int y = 0; y * 256 < selection.mask->height(); ++y)
            for (int x = 0; x * 256 < selection.mask->width(); ++x)
                if (selection.mask->block_present(x, y))
                    result.emplace(x, y);
    return result;
}
void depth_predicates() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto data = retas::make_document(4, 1, depth);
        auto& r = *data.active_plane()->raster;
        if (depth == 1) {
            for (int x = 0; x < 4; ++x)
                raw(r, x, 0, x % 2);
            bits(solve(data, Command::Color, {0, 0, 0, 1}), {0, 1, 0, 1});
            bits(solve(data, Command::Color, {1, 2, 3, 0}), {1, 0, 1, 0});
        } else if (depth == 8) {
            for (int x = 0; x < 4; ++x)
                raw(r, x, 0, x == 2 ? 0xed : x);
            bits(solve(data, Command::Color, {0x12ff, 0xff00, 0, 0xffff}), {0, 0, 1, 0});
        } else if (depth < 32) {
            for (int x = 0; x < 4; ++x)
                raw(r, x, 0, x);
            bits(solve(data, Command::Color, {}), {0, 0, 0, 0});
            bits(solve(data, Command::NotColor, {}), {1, 1, 1, 1});
        } else {
            const retas::Pixel reference{0x12ff, 0x34aa, 0x56bb, 0x78cc};
            if (depth == 32) {
                raw(r, 0, 0, 0x78123456);
                raw(r, 1, 0, 0x78123457);
                raw(r, 2, 0, 0x00123456);
                raw(r, 3, 0, 0x79123456);
            } else {
                raw(r, 0, 0, 0x78cc12ff34aa56bb);
                raw(r, 1, 0, 0x78cc12fe34aa56bb);
                raw(r, 2, 0, 0x000012ff34aa56bb);
                raw(r, 3, 0, 0x78cd12ff34aa56bb);
            }
            bits(solve(data, Command::Color, reference), {1, 0, 0, 0});
            bits(solve(data, Command::NotColor, reference), {0, 1, 1, 1});
        }
        check(data.active_plane()->raster->depth == depth, "selection preserves artwork depth");
    }
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto data = retas::make_document(768, 1, depth);
        auto& r = *data.active_plane()->raster;
        raw(r, 0, 0, depth == 32 ? 0x00ffffff : depth == 64 ? 0x0000ffffffffffff : 0);
        raw(r, 512, 0, 0);
        const auto selected = solve(data, Command::Color, {0, 0, 0, 0});
        check(selected.mask && selected.mask->test(256, 0),
              "missing tile matches WORD-alpha-zero reference at every depth");
        if (depth == 32 || depth == 64)
            check(!selected.mask->test(0, 0) && selected.mask->test(512, 0),
                  "transparent RGB is exact for present32/64 blocks and distinct from missing");
        check(!solve(data, Command::Color, {0x1234, 0, 0, 1}).contains_local(256, 0),
              "nonzero WORD alpha rejects missing tile even when byte alpha truncates to zero");
    }
}
void plane_modes() {
    for (int depth : {32, 64}) {
        auto data = retas::make_document(4, 1, depth);
        data.active_plane()->common.opacity_mode = 4;
        auto& r = *data.active_plane()->raster;
        // Literal native luma: high-byte(0x12,0x34,0x56)->45; WORDs->11786.
        const retas::Pixel reference{0x1234, 0x3456, 0x5678, 0};
        const unsigned expected = depth == 32 ? 45 : 11786;
        raw(r, 0, 0, std::uint64_t(expected) << (depth == 32 ? 24 : 48));
        raw(r, 1, 0, std::uint64_t(expected + 1) << (depth == 32 ? 24 : 48));
        raw(r, 2, 0, (std::uint64_t(expected) << (depth == 32 ? 24 : 48)) | 0x1234);
        raw(r, 3, 0, 0);
        bits(solve(data, Command::Color, reference), {1, 0, 1, 0});
        check(!retas::can_select_raster_color(data, Command::ColorSpace), "SPACE query excludes mode4");
        data.active_plane()->common.opacity_mode = 5;
        raw(r, 0, 0, depth == 32 ? 0x12ffffff : 0x1234ffffffffffff);
        raw(r, 1, 0, depth == 32 ? 0x00123456 : 0x0000123434565678);
        raw(r, 2, 0, depth == 32 ? 0x00ffffff : 0x0000ffffffffffff);
        raw(r, 3, 0, 0);
        bits(solve(data, Command::Color, {0, 0, 0, 0}),
             depth == 32 ? std::initializer_list<bool>{1, 0, 1, 1} : std::initializer_list<bool>{0, 0, 0, 1});
        bits(solve(data, Command::Color, {65535, 65535, 65535, 65535}),
             depth == 32 ? std::initializer_list<bool>{1, 0, 1, 0} : std::initializer_list<bool>{0, 0, 0, 0});
    }
}
void color_space() {
    const std::array<retas::Pixel, 9> palette{
        {retas::Pixel::rgba8(0, 0, 0), retas::Pixel::rgba8(255, 255, 255), retas::Pixel::rgba8(255, 0, 0),
         retas::Pixel::rgba8(0, 255, 0), retas::Pixel::rgba8(0, 0, 255), retas::Pixel::rgba8(255, 255, 0),
         retas::Pixel::rgba8(255, 0, 255), retas::Pixel::rgba8(0, 255, 255), retas::Pixel::rgba8(255, 0, 0, 0)}};
    for (int depth : {32, 64}) {
        auto data = retas::make_document(9, 1, depth);
        for (int x = 0; x < 9; ++x)
            data.active_plane()->raster->set_pixel(x, 0, palette[x]);
        bits(solve(data, Command::ColorSpace, {}), {0, 0, 1, 1, 1, 1, 0, 1, 0});
        auto previous = retas::rectangle_selection({0, 0, 1, 1});
        bits(solve(data, Command::ColorSpace, {}, previous, true), {1, 0, 1, 1, 1, 1, 0, 1, 0});
    }
    for (int depth : {1, 2, 8, 16, 24}) {
        retas::Document document(retas::make_document(4, 1, depth));
        document.set_region_selection(retas::rectangle_selection({1, 0, 1, 1}, {}, {4, 1}));
        const auto previous = document.region_selection;
        check(document.select_raster_color(Command::ColorSpace, {}, "space") && document.region_selection == previous &&
                  document.can_undo() && !document.modified(),
              "SPACE below32 skips worker but keeps admitted selection history");
        document.undo();
        check(document.region_selection == previous, "SPACE no-op Undo preserves prior selection");
    }
    auto threshold = retas::make_document(2, 1, 64);
    threshold.active_plane()->raster->set_pixel(0, 0, {45781, 56156, 2506, 65535});
    threshold.active_plane()->raster->set_pixel(1, 0, {45781, 56156, 2505, 65535});
    bits(solve(threshold, Command::ColorSpace, {}), {0, 1});
}
void coordinates_and_storage() {
    auto data = retas::make_document(20, 2);
    auto& owner = data.layers[0];
    owner.common.x = -5;
    owner.common.resolution = 72;
    auto& plane = *data.active_plane();
    plane.common.x = 30;
    plane.common.resolution = 288;
    plane.raster = retas::Raster(40, 2, 32, 288);
    plane.common.width = 40;
    raw(*plane.raster, 6, 0, 0xff000000);
    raw(*plane.raster, 26, 0, 0xff000000);
    auto carrier = retas::cleared_selection({-2, 0}, {520, 260});
    carrier.vector_flags = 0xBEE;
    auto selected = solve(data, Command::Color, retas::Pixel::rgba8(0, 0, 0), carrier);
    check(selected.bounds == retas::Rect{3, 0, 1, 1} && selected.origin == carrier.origin &&
              selected.carrier_size == carrier.carrier_size && selected.vector_flags == carrier.vector_flags,
          "scan is page-minus-owner, ignores child position/DPI ratio, translates into retained carrier");
    data = retas::make_document(1024, 1);
    raw(*data.active_plane()->raster, 1, 0, 0xff000000);
    raw(*data.active_plane()->raster, 768, 0, 0xff000000);
    selected = solve(data, Command::Color, retas::Pixel::rgba8(0, 0, 0));
    check(selected.bounds == retas::Rect{1, 0, 768, 1} &&
              blocks(selected) == std::set<std::pair<int, int>>{{0, 0}, {1, 0}, {2, 0}, {3, 0}},
          "nested write-locked extent scan supplies dense scratch blocks across holes inside tight Copy bounds");
    for (bool present : {false, true})
        for (bool full_width : {false, true}) {
            retas::BinaryMask incoming(512, 512);
            if (present) {
                incoming.set(full_width ? 0 : 1, 255);
                if (full_width)
                    incoming.set(255, 255);
            }
            const auto result =
                retas::combine_selection_mask({}, retas::SelectionCombine::Replace, 512, 512,
                                              {full_width ? 0 : 1, 255, full_width ? 256 : 1, 1}, incoming);
            check(blocks(result) == (full_width ? std::set<std::pair<int, int>>{{0, 0}}
                                                : std::set<std::pair<int, int>>{{0, 0}, {0, 1}}),
                  "Copy1 partial-width NextY keeps empty next row; full256 branch has no terminal advance");
            check(bool(result.mask->test(full_width ? 0 : 1, 255)) == present,
                  "Copy1 physical cursor does not invent selected bits");
        }
    data = retas::make_document(512, 512);
    raw(*data.active_plane()->raster, 1, 255, 0xff000000);
    selected = solve(data, Command::Color, retas::Pixel::rgba8(0, 0, 0));
    check(selected.bounds == retas::Rect{1, 255, 1, 1} &&
              blocks(selected) == std::set<std::pair<int, int>>{{0, 0}, {0, 1}},
          "color Replace exposes one-past Copy1 row presence");
    auto old = retas::rectangle_selection({2, 1, 1, 1}, {9, 7}, {520, 260});
    data = retas::make_document(4, 2);
    check(solve(data, Command::ColorAdd, retas::Pixel::rgba8(0, 0, 0), old) == old,
          "empty ColorAdd retains old state, carrier and origin");
    selected = solve(data, Command::Color, retas::Pixel::rgba8(0, 0, 0), old);
    check(!selected.active() && selected.origin == std::array<int, 2>{} && selected.carrier_size == old.carrier_size &&
              !selected.mask,
          "empty Replace clears selection and resets origin while retaining carrier");
}
void history_and_failures() {
    auto data = retas::make_document(8, 6);
    raw(*data.active_plane()->raster, 2, 2, 0xff000000);
    const auto wire = retas::encode_cel(data);
    retas::Document document(data);
    auto previous = retas::rectangle_selection({0, 0, 1, 1}, {}, {8, 6});
    document.set_region_selection(previous);
    check(document.select_raster_color(Command::Color, retas::Pixel::rgba8(0, 0, 0), "color") &&
              document.region_selection.bounds == retas::Rect{2, 2, 1, 1} && document.can_undo() &&
              !document.modified() && retas::encode_cel(document.data) == wire,
          "color records selection-only history and preserves exact artwork");
    const auto selected = document.region_selection;
    document.undo();
    check(document.region_selection == previous && document.can_redo(), "one Undo restores old selection");
    document.redo();
    check(document.region_selection == selected && !document.modified(),
          "one Redo restores prepared color mask without dirtying artwork");
    for (int gate = 0; gate < 4; ++gate) {
        auto hidden = data;
        if (gate == 0)
            hidden.layers[0].common.flags[1] = 0;
        if (gate == 1)
            hidden.active_plane()->common.flags[1] = 0;
        if (gate == 2)
            hidden.layers[0].family |= 0x40000000;
        if (gate == 3)
            hidden.active_plane()->common.opacity_mode = 4;
        retas::Document rejected(hidden);
        check(!rejected.select_raster_color(gate == 3 ? Command::ColorSpace : Command::Color, {}, "gate") &&
                  !rejected.can_undo(),
              "native query gate rejects without history");
    }
    auto busy = data;
    busy.layers[0].common.flags[0] = 1;
    busy.active_plane()->common.flags[0] = 2;
    busy.active_plane()->family |= 0x200000;
    check(retas::can_select_raster_color(busy, Command::Color),
          "busy and Wand-only family gates do not reject color commands");
    auto pixels = retas::make_document(2, 2);
    raw(*pixels.active_plane()->raster, 0, 0, 0xff000000);
    retas::FloatingSelection payload;
    payload.kind = retas::FloatingKind::General;
    payload.capture_frame = payload.tight_bounds = {0, 0, 2, 2};
    payload.layers = std::make_shared<const std::vector<retas::Layer>>(pixels.layers);
    for (bool local : {false, true}) {
        auto initial = retas::make_document(8, 6);
        initial.layers[0].common.flags[2] = 1;
        initial.active_plane()->common.flags[2] = 1;
        retas::Document floating(initial);
        if (local) {
            floating.data = data;
            floating.data.layers[0].common.flags[2] = 1;
            floating.data.active_plane()->common.flags[2] = 1;
            floating.set_region_selection(retas::rectangle_selection({1, 1, 3, 3}));
            floating.begin_floating_selection_move("capture");
            floating.move_floating_selection(1, 0);
        } else
            floating.paste_foreign_floating(payload, "prior");
        const auto pending = floating.floating_selection();
        const auto before = floating.region_selection;
        const auto cel = retas::encode_cel(floating.data);
        check(floating.select_raster_color(Command::Color, retas::Pixel::rgba8(0, 0, 0), "color") &&
                  !floating.has_floating_selection(),
              "color scans settled prior floating artwork");
        const auto after = floating.region_selection;
        const auto settled = retas::encode_cel(floating.data);
        floating.undo();
        check(floating.has_floating_selection() && floating.floating_selection()->layers == pending->layers,
              "one Undo restores floating payload");
        check(floating.region_selection == before, "one Undo restores old selection");
        check(retas::encode_cel(floating.data) == cel, "one Undo restores prior artwork");
        floating.redo();
        check(!floating.has_floating_selection() && floating.region_selection == after &&
                  retas::encode_cel(floating.data) == settled,
              "one Redo restores settlement and color selection");
    }
    document.undo();
    const auto before = document.region_selection;
    const auto generation = document.state_generation();
    const auto source = retas::encode_cel(document.data);
    bool success{};
    int failed{};
    for (long allocation = 0; allocation < 256 && !success; ++allocation) {
        try {
            fail_after = allocation;
            document.select_raster_color(Command::Color, retas::Pixel::rgba8(0, 0, 0), "allocation");
            fail_after = -1;
            success = true;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failed;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        if (!success)
            check(document.region_selection == before && document.state_generation() == generation &&
                      document.can_redo() && retas::encode_cel(document.data) == source,
                  "allocation failure preserves selection, CEL and Redo");
    }
    check(success && failed > 0, "failure sweep reaches successful color publication");
    document.undo();
    std::stop_source stop;
    stop.request_stop();
    bool rejected{};
    try {
        document.select_raster_color(Command::Color, {}, "stop", false, stop.get_token());
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    check(rejected && document.region_selection == before && document.can_redo(),
          "observed stop leaves selection and Redo untouched");
    auto invalid = data;
    invalid.active_plane()->raster->tiles[{0, 0}] = std::make_shared<retas::Bytes>(1);
    rejected = false;
    try {
        solve(invalid, Command::Color, {});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    check(rejected, "malformed backing rejects before sampling");
    for (long allocation = 0; allocation < 128; ++allocation) {
        retas::Document candidate(retas::make_document(8, 6));
        candidate.select_region(retas::rectangle_selection({1, 1, 1, 1}, {}, {8, 6}), "prior");
        candidate.undo();
        const auto late = retas::rectangle_selection({4, 3, 1, 1}, {}, {8, 6});
        reentry_document = &candidate;
        reentry_selection = &late;
        reentered = false;
        reenter_after = allocation;
        try {
            candidate.select_raster_color(Command::Color, {}, "reentry");
        } catch (const std::logic_error&) {
        }
        reenter_after = -1;
        reentry_document = nullptr;
        reentry_selection = nullptr;
        if (!reentered)
            break;
        check(candidate.region_selection == late && candidate.can_redo() && !candidate.can_undo(),
              "newer reentrant selection and Redo survive every allocation point, including history slots");
    }
    for (long allocation = 0; allocation < 128; ++allocation) {
        retas::Document candidate(retas::make_document(8, 6));
        candidate.select_region(retas::rectangle_selection({1, 1, 1, 1}, {}, {8, 6}), "prior");
        candidate.undo();
        const auto old = candidate.region_selection;
        std::stop_source delayed;
        allocation_stop = &delayed;
        reentered = false;
        reenter_after = allocation;
        try {
            candidate.select_raster_color(Command::Color, {}, "late stop", false, delayed.get_token());
        } catch (const std::runtime_error&) {
        }
        reenter_after = -1;
        allocation_stop = nullptr;
        if (!reentered)
            break;
        check(candidate.region_selection == old && candidate.can_redo() && !candidate.can_undo(),
              "stop requested by any preparation/history allocation leaves candidate unpublished");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (reenter_after == 0) {
        reenter_after = -1;
        reentered = true;
        if (allocation_stop)
            allocation_stop->request_stop();
        else
            reentry_document->set_region_selection(*reentry_selection);
    } else if (reenter_after > 0)
        --reenter_after;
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
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        depth_predicates();
        plane_modes();
        color_space();
        coordinates_and_storage();
        history_and_failures();
        std::cout << checks << " selection color checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        fail_after = -1;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
