#include "retas/document_geometry.hpp"
#include "retas/capacity.hpp"
#include "retas/floating.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>

namespace {
long fail_after = -1, stop_after = -1;
std::stop_source* stopping{};
retas::ImageResolutionRequest* mutate_packet{};
retas::Bytes* mutate_backing{};
int tile_trigger{};
unsigned checks{};
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool failed{};
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
using namespace retas;
ImageResolutionRequest request(int w, int h, double dpi = 72, bool resample = true) {
    return {{2.5, 1, 72}, {3.5, 2, 81}, dpi, w, h, resample};
}
Document fixture(int depth = 32) {
    auto data = make_document(4, 4, depth);
    auto& raster = *data.layers[0].planes[0].raster;
    data.layers[0].common.flags[2] = 1;
    data.layers[0].planes[0].common.flags[2] = 1;
    raster.tiles[{0, 0}] = std::make_shared<Bytes>(raster.tile_bytes());
    auto& b = *raster.tiles.at({0, 0});
    if (depth == 1 || depth == 2)
        std::fill(b.begin(), b.end(), 255);
    else
        for (std::size_t i = 0; i < b.size(); i += depth / 8) {
            if (depth == 8)
                b[i] = 11;
            else if (depth == 16) {
                b[i] = 23;
                b[i + 1] = 31;
            } else if (depth == 24) {
                b[i] = 17;
                b[i + 1] = 29;
                b[i + 2] = 41;
            } else if (depth == 32) {
                b[i] = 17;
                b[i + 1] = 29;
                b[i + 2] = 41;
                b[i + 3] = 50;
            } else {
                constexpr std::array<unsigned, 8> lanes{5, 86, 3, 52, 1, 18, 7, 127};
                std::copy(lanes.begin(), lanes.end(), b.begin() + i);
            }
        }
    return Document(std::move(data));
}
void history(Document& d) {
    d.transact("first", [](auto& data) { data.layers[0].common.opacity = 80; });
    d.transact("second", [](auto& data) { data.layers[0].common.opacity = 60; });
    d.undo();
}
struct State {
    Bytes bytes;
    bool modified, undo, redo, floating;
    RegionSelection selection;
    std::uint64_t generation, selected, floated;
};
State state(const Document& d) {
    return {encode_cel(d.data),
            d.modified(),
            d.can_undo(),
            d.can_redo(),
            d.has_floating_selection(),
            d.region_selection,
            d.state_generation(),
            d.region_selection_generation(),
            d.floating_selection_generation()};
}
bool same(const State& a, const State& b) {
    return a.bytes == b.bytes && a.modified == b.modified && a.undo == b.undo && a.redo == b.redo &&
           a.floating == b.floating && a.selection == b.selection && a.generation == b.generation &&
           a.selected == b.selected && a.floated == b.floated;
}
void metadata() {
    auto d = fixture();
    history(d);
    d.set_region_selection(rectangle_selection({1, 1, 2, 2}));
    d.data.base.lengths[14] = {20, 3, 72};
    d.data.base.lengths[15] = {30, 5, 32};
    d.data.base.lengths[12] = {12, 3, 44};
    auto packet = request(4, 4, 288, false);
    packet.width = {2, 1, 0};
    packet.height = {7, -2, -1};
    const auto raw = *d.data.layers[0].planes[0].raster->tiles.at({0, 0});
    const auto grid = d.grid;
    const auto generation = d.state_generation();
    auto outcome = d.change_image_resolution(packet);
    check(!outcome.geometry_changed && outcome.metadata_changed && d.modified(),
          "Equal geometry Resolution still dirties accepted metadata");
    check(!d.can_undo() && !d.can_redo() && d.region_selection.state == SelectionLayerState::Cleared &&
              d.state_generation() == generation + 1,
          "Equal Resolution clears both history directions and selection helper");
    check(d.data.base.dpi == 144 && d.data.base.dialog_dpi == 288, "Resample0 separates actual and dialog DPI");
    check(d.data.base.lengths[14] == Length{2, 1, 72} && d.data.base.lengths[15] == Length{7, 5, 32},
          "Dialog Length assignment retains each destination unit/reference conditionally");
    check(d.data.base.lengths[12] == Length{12, 3, 44} && d.data.base.lengths[0] == Length{4, 0, 144},
          "Dialog Lengths use14/15 while page becomes pixel Lengths");
    check(*d.data.layers[0].planes[0].raster->tiles.at({0, 0}) == raw && d.grid == grid,
          "Metadata-only leaves physical planes and secondary Grid unchanged");
    auto opaque = fixture();
    opaque.data.layers[0].family = 0x40020000;
    opaque.data.layers[0].opaque = true;
    check(opaque.change_image_resolution(request(4, 4, 72, false)).metadata_changed,
          "Metadata-only Resolution never dispatches opaque root handlers");
    auto rejected = fixture();
    history(rejected);
    const auto before = state(rejected);
    auto cancelled = rejected.change_image_resolution(request(2, 2), false);
    check(!cancelled.metadata_changed && same(state(rejected), before),
          "Declined confirmation retains document and histories");
}
void all_depths_and_roots() {
    constexpr std::array<std::uint32_t, 11> roots{0x10000100, 0x10010000, 0x10000400, 0x10008000,
                                                  0x10020000, 0x10040000, 0x11000800, 0x12000200,
                                                  0x14002000, 0x11001000, 0x18004000};
    constexpr std::array<int, 7> depths{1, 2, 8, 16, 24, 32, 64};
    const std::array<Bytes, 7> prefixes{
        {{0xc0}, {0xf0}, {11}, {23, 31}, {17, 29, 41}, {17, 29, 41, 50}, {5, 86, 3, 52, 1, 18, 7, 127}}};
    for (auto root : roots)
        for (std::size_t n = 0; n < depths.size(); ++n) {
            auto d = fixture(depths[n]);
            d.data.layers[0].family = root;
            d.data.layers[0].common.flags = {7, 0, 9, 11, 13};
            d.data.layers[0].planes[0].common.flags = {3, 0, 5, 7, 9};
            const auto position = d.data.layers[0].planes[0].common.position;
            auto out = d.change_image_resolution(request(2, 2));
            const auto& p = d.data.layers[0].planes[0];
            const auto& r = *p.raster;
            check(out.geometry_changed && out.metadata_changed && d.data.base.width() == 2 && d.data.base.height() == 2,
                  "Every admitted root processes every normal depth independent of visibility/lock");
            check(d.data.base.dpi == 72 && d.data.base.dialog_dpi == 72 && r.width == 2 && r.height == 2 &&
                      r.resolution == 72 && p.common.position == position,
                  "Resolution adopts target DPI and preserves typed plane position");
            const auto& b = *r.tiles.at({0, 0});
            check(std::equal(prefixes[n].begin(), prefixes[n].end(), b.begin()),
                  "All-depth Document route produces independent literal raw bytes");
            auto reopened = decode_cel(encode_cel(d.data));
            const auto& saved = *reopened.layers[0].planes[0].raster;
            check(saved.width == 2 && saved.height == 2 && saved.resolution == 72 && saved.depth == depths[n],
                  "Production CEL reopen retains same-depth target metadata");
            check(std::equal(prefixes[n].begin(), prefixes[n].end(), saved.tiles.at({0, 0})->begin()),
                  "Production CEL reopen retains nonempty literal target bytes");
        }
    auto no_resample = fixture();
    no_resample.change_image_resolution(request(2, 2, 288, false));
    check(no_resample.data.base.dpi == 144 && no_resample.data.layers[0].planes[0].raster->width == 2,
          "Worker explicit pixels can resize even with Resample0");
    auto dpi_only = fixture();
    const auto bytes = *dpi_only.data.layers[0].planes[0].raster->tiles.at({0, 0});
    dpi_only.change_image_resolution(request(4, 4, 288));
    check(dpi_only.data.layers[0].planes[0].raster->resolution == 288 &&
              *dpi_only.data.layers[0].planes[0].raster->tiles.at({0, 0}) == bytes,
          "DPI-only change uses full raw identity without losing padding");
    Document zero_source(make_document(1, 1));
    auto& plane = zero_source.data.layers[0].planes[0];
    plane.common.resolution = 72;
    plane.raster->resolution = 72;
    plane.raster->set_pixel(0, 0, Pixel::rgba8(3, 5, 7));
    zero_source.change_image_resolution(request(10, 10));
    check(zero_source.data.layers[0].planes[0].raster->width == 5 &&
              zero_source.data.layers[0].planes[0].raster->resolution == 36 &&
              zero_source.data.layers[0].planes[0].raster->tiles.empty(),
          "Truncated zero source extent installs a positive-size empty offscreen as native dispatcher does");
}
void frame_text() {
    for (int mode : {0, 3}) {
        auto d = fixture();
        d.data.base.frame_mode = mode;
        d.data.base.lengths[2] = {10, 0, 72};
        d.data.base.lengths[3] = {-5, 0, 72};
        auto frame = d.data.layers[0];
        frame.family = 0x40001000;
        frame.common.x = 3;
        frame.common.y = -2;
        frame.common.width = frame.common.height = 0;
        auto& child = frame.planes[0];
        child.family = 0x40001008;
        child.raster.reset();
        child.specific = {1, 2, 3, 4};
        child.common.x = 8;
        child.common.y = -9;
        child.common.resolution = 216;
        child.common.width = child.common.height = 0;
        auto text = frame;
        text.family = 0x40000800;
        text.common.x = 7;
        text.common.y = -8;
        text.planes[0].family = 0x40000004;
        d.data.layers.push_back(frame);
        d.data.layers.push_back(text);
        d.change_image_resolution(request(3, 3, 288));
        const auto& f = d.data.layers[1];
        const auto& t = d.data.layers[2];
        check(f.common.x == 0 && f.common.y == 0 && t.common.x == 7 && t.common.y == -8,
              "Frame normalizes root origin; Text restores its serialized point");
        check(f.planes[0].common.width == 4 && f.planes[0].common.height == 4 && f.planes[0].common.resolution == 432 &&
                  f.planes[0].common.x == 8 && f.planes[0].common.y == -9 && f.planes[0].specific == child.specific,
              "Cross-DPI Frame children update only dimensions and DPI, retaining point and specific payload");
        if (mode == 0)
            check(d.data.base.lengths[2] == Length{1, 0, 288} && d.data.base.lengths[4] == Length{3, 0, 288},
                  "Frame-mode0 sets pixel frame dimensions and target center");
        else
            check(d.data.base.lengths[2] == Length{17, 0, 144} && d.data.base.lengths[3] == Length{-8, 0, 144},
                  "Independent Frame origin uses old document DPI then subtracts old root point");
    }
    for (const Length origin : std::array<Length, 3>{{{11, 0, 0}, {11, 4, 144}, {11, 42, 144}}}) {
        auto d = fixture();
        d.data.base.frame_mode = 3;
        d.data.base.lengths[2] = origin;
        Layer f;
        f.family = 0x40001000;
        f.common.x = 3;
        d.data.layers.push_back(f);
        d.change_image_resolution(request(3, 3));
        check(d.data.base.lengths[2] == Length{-3, 0, 144},
              "Native zero-reference and unsupported-unit origin branches return zero");
    }
    {
        auto d = fixture();
        d.data.base.frame_mode = 3;
        d.data.base.lengths[2] = {0.5, 3, std::numeric_limits<double>::quiet_NaN()};
        Layer f;
        f.family = 0x40001000;
        f.common.x = 3;
        d.data.layers.push_back(f);
        d.change_image_resolution(request(3, 3));
        check(d.data.base.lengths[2] == Length{69, 0, 144},
              "Physical Frame origin ignores its inactive quiet-NaN reference");
    }
    auto d = fixture();
    auto& l = d.data.layers[0];
    l.common.x = 1;
    l.common.y = -1;
    auto& p = l.planes[0];
    p.common.x = 2;
    p.common.y = 0;
    p.common.position = {Length{99, 3, 75}, Length{-5, 2, 70}};
    p.common.width = p.common.height = 6;
    p.common.resolution = 216;
    p.raster = Raster(6, 6, 32, 216);
    p.raster->set_pixel(0, 1, Pixel::rgba8(10, 20, 30, 255));
    d.change_image_resolution(request(2, 2, 72));
    const auto& after = d.data.layers[0].planes[0];
    check(after.common.width == 3 && after.common.height == 3 && after.common.resolution == 108 &&
              after.common.x == 0 && after.common.y == 0 && after.common.position[0] == Length{99, 3, 75},
          "Cross-DPI raster source uses cached owner and plane offsets, then resets cached plane point");
    check(after.raster->pixel(0, 0) == Pixel::rgba8(108, 114, 120, 153),
          "Independently clipped cross-DPI source maps to whole target using literal area footprint");
}
void failures() {
    auto malformed = fixture();
    malformed.data.layers.push_back(malformed.data.layers[0]);
    malformed.data.layers.back().family = 0x40020000;
    const auto before = state(malformed);
    rejects([&] { malformed.change_image_resolution(request(2, 2)); },
            "Unsupported later root refuses whole Resolution");
    check(same(state(malformed), before), "Failed root admission publishes no geometry/history/dirty");
    auto d = fixture();
    auto packet = request(2, 2);
    mutate_packet = &packet;
    tile_trigger = 1;
    auto out = d.change_image_resolution(packet);
    mutate_packet = nullptr;
    check(packet.pixel_width == 99 && out.target.width == 2 && d.data.base.width() == 2 && d.data.base.dpi == 72,
          "Reentrant caller packet changes cannot split prepared geometry from metadata");
    auto alias = fixture();
    auto backing = alias.data.layers[0].planes[0].raster->tiles.at({0, 0});
    const auto generation = alias.state_generation();
    mutate_backing = backing.get();
    tile_trigger = 2;
    rejects([&] { alias.change_image_resolution(request(2, 2)); },
            "Deep source alias mutation invalidates prepared Resolution");
    mutate_backing = nullptr;
    check(alias.data.base.width() == 4 && alias.state_generation() == generation && !alias.modified(),
          "Stale preparation retains foreign bytes without committing geometry");
    for (bool floating : {false, true}) {
        int failures{};
        bool success{};
        for (long n = 0; n < 200; ++n) {
            auto item = fixture();
            history(item);
            item.set_region_selection(rectangle_selection({0, 0, 2, 2}));
            if (floating) {
                check(item.begin_floating_selection_move("resolution prelude") && item.floating_selection() &&
                          !item.floating_selection()->layers->empty(),
                      "Resolution sweep captures actual selected raster pixels");
            }
            const auto initial = state(item);
            try {
                fail_after = n;
                item.change_image_resolution(request(2, 2));
                fail_after = -1;
                success = true;
                check(!item.can_undo() && !item.can_redo() && !item.has_floating_selection(),
                      "Successful Resolution clears even preceding floating history");
                break;
            } catch (const std::bad_alloc&) {
                fail_after = -1;
                ++failures;
                check(same(state(item), initial),
                      "Every failed preparation allocation preserves document/history/selection/floating");
            }
        }
        check(success && failures > 0, "Allocation sweep reaches real Resolution publication");
    }
    int cancelled{};
    for (long n = 0; n < 200; ++n) {
        auto item = fixture();
        const auto initial = state(item);
        std::stop_source stop;
        stopping = &stop;
        stop_after = n;
        bool failed{};
        try {
            item.change_image_resolution(request(2, 2), true, stop.get_token());
        } catch (const std::exception&) {
            failed = true;
        }
        stop_after = -1;
        stopping = nullptr;
        if (stop.stop_requested()) {
            ++cancelled;
            check(failed && same(state(item), initial),
                  "Stop at every allocation, including final source guard, leaves no partial result");
        } else {
            check(!failed && cancelled > 0, "Stop sweep reaches successful uncancelled Resolution");
            break;
        }
    }
    // An off-page source exercises the full page reservation without
    // allocating a dense 400-million-pixel image.
    if constexpr (capacity::pixels >= 400'000'000) {
        auto large = fixture();
        large.data.layers.front().common.x = -8;
        const auto result = large.change_image_resolution(request(20000, 20000));
        const auto& raster = *large.data.layers.front().planes.front().raster;
        check(result.geometry_changed && raster.width == 20000 && raster.height == 20000 && raster.tiles.empty(),
              "A representable page with a clipped-out source stays sparse");
    }
    auto invalid = fixture();
    history(invalid);
    const auto original = state(invalid);
    for (auto packet :
         {request(0, 2), request(2, 2, 0), request(capacity::extent + 1, 1), request(1, capacity::extent + 1)}) {
        rejects([&] { invalid.change_image_resolution(packet); }, "Invalid packet was accepted");
        check(same(state(invalid), original), "Invalid packet changed the document or history");
    }
    rejects([&] { invalid.change_image_resolution(request(2, 2, std::numeric_limits<double>::denorm_min())); },
            "Positive finite DPI whose canonical page division overflows is refused");
    check(same(state(invalid), original), "Canonical page numeric rejection preserves all state");
}
}  // namespace
void* operator new(std::size_t n) {
    if (stop_after == 0) {
        stop_after = -1;
        stopping->request_stop();
    } else if (stop_after > 0)
        --stop_after;
    if (n == 262144 && tile_trigger > 0 && --tile_trigger == 0) {
        if (mutate_packet) {
            mutate_packet->pixel_width = 99;
            mutate_packet->dpi = 999;
        }
        if (mutate_backing)
            (*mutate_backing)[0] ^= 0x55;
    }
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        metadata();
        all_depths_and_roots();
        frame_text();
        failures();
        std::cout << checks << " document resolution contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = stop_after = -1;
        std::cerr << "Resolution contract " << checks << " failed: " << e.what() << '\n';
        return 1;
    }
}
