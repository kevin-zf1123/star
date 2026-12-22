#include "retas/document_geometry.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <new>
#include <stop_token>
#include <unistd.h>
namespace {
int checks{};
long fail_after = -1;
int tile_allocations{}, mutate_at{};
retas::Bytes* mutable_alias{};
std::stop_source* stop_on_tile{};
std::stop_source* stop_on_allocation{};
long stop_after = -1;
retas::Document* reentrant_document{};
int mutation_mode{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
template <class F> void reject(F f, const char* message) {
    bool threw{};
    try {
        f();
    } catch (const std::exception&) {
        threw = true;
    }
    check(threw, message);
}
retas::ImageSizeRequest size(int w, int h, int placement = 1) {
    return {{double(w), 0, 144}, {double(h), 0, 144}, placement, {}};
}
retas::Document fixture(int depth = 32) {
    auto data = retas::make_document(300, 280, depth);
    data.layers[0].common.flags = {7, 0, 9, 0, 11};
    data.layers[0].planes[0].common.flags = {3, 0, 5, 0, 7};
    data.layers[0].planes[0].raster->set_pixel(260, 270, retas::Pixel::rgba8(17, 34, 51, 0));
    data.layers[0].planes[0].raster->set_pixel(299, 279, retas::Pixel::rgba8(91, 73, 55, 127));
    return retas::Document(std::move(data));
}
struct State {
    retas::Bytes content;
    retas::RegionSelection selected;
    bool modified, undo, redo, floating;
    std::uint64_t generation, selection_generation, floating_generation;
};
State state(const retas::Document& d) {
    return {retas::encode_cel(d.data),
            d.region_selection,
            d.modified(),
            d.can_undo(),
            d.can_redo(),
            d.has_floating_selection(),
            d.state_generation(),
            d.region_selection_generation(),
            d.floating_selection_generation()};
}
bool same(const State& a, const State& b) {
    return a.content == b.content && a.selected == b.selected && a.modified == b.modified && a.undo == b.undo &&
           a.redo == b.redo && a.floating == b.floating && a.generation == b.generation &&
           a.selection_generation == b.selection_generation && a.floating_generation == b.floating_generation;
}
void history(retas::Document& d) {
    d.transact("preceding pixels",
               [](auto& data) { data.layers[0].planes[0].raster->set_pixel(1, 1, retas::Pixel::rgba8(4, 5, 6)); });
    d.transact("redo pixels",
               [](auto& data) { data.layers[0].planes[0].raster->set_pixel(2, 2, retas::Pixel::rgba8(7, 8, 9)); });
    d.undo();
}
void sweep(bool with_floating) {
    int failures{};
    for (long i = 0; i < 250; ++i) {
        auto d = fixture();
        if (with_floating) {
            d.data.layers[0].common.flags[0] = d.data.layers[0].common.flags[1] = 1;
            d.data.layers[0].planes[0].common.flags[0] = d.data.layers[0].planes[0].common.flags[1] = 1;
        }
        history(d);
        d.set_region_selection(retas::rectangle_selection({0, 0, 3, 3}));
        if (with_floating)
            d.begin_floating_selection_move("capture before geometry");
        const auto before = state(d);
        try {
            fail_after = i;
            d.change_image_size(size(200, 180));
            fail_after = -1;
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(same(state(d), before),
                  "allocation failure preserves geometry/history/selection/floating/dirty/generations");
            continue;
        } catch (...) {
            fail_after = -1;
            throw;
        }
        check(failures > 0, "real geometry allocation sweep exercises failures");
        return;
    }
    throw std::runtime_error("geometry allocation sweep never completed");
}
}  // namespace
void* operator new(std::size_t n) {
    if (stop_after == 0) {
        stop_after = -1;
        stop_on_allocation->request_stop();
    } else if (stop_after > 0)
        --stop_after;
    if (n == 262144 || n == 524288) {
        ++tile_allocations;
        if (mutate_at && tile_allocations == mutate_at) {
            if (mutable_alias)
                (*mutable_alias)[0] ^= 0x55;
            if (stop_on_tile)
                stop_on_tile->request_stop();
            if (reentrant_document) {
                if (mutation_mode == 1)
                    reentrant_document->set_region_selection(reentrant_document->region_selection);
                else if (mutation_mode == 2)
                    reentrant_document->grid.origin[0] = 317;
                else if (mutation_mode == 3)
                    reentrant_document->guide.enabled = false;
                else if (mutation_mode == 4)
                    reentrant_document->data.layers[0].runtime_vector_high_water[1] = 63;
            }
        }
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
        using namespace retas;
        const std::array<std::array<int, 2>, 9> odd{
            {{{0, 0}}, {{1, 0}}, {{3, 0}}, {{3, 1}}, {{3, 3}}, {{1, 3}}, {{0, 3}}, {{0, 1}}, {{1, 1}}}};
        auto b = make_document(103, 101).base;
        for (int p = 1; p <= 9; ++p) {
            auto t = image_size_target(b, size(100, 98, p));
            check(t == Rect{odd[p - 1][0], odd[p - 1][1], 100, 98}, "all nine native odd-positive anchors");
            auto bigger = image_size_target(b, size(106, 104, p));
            check(bigger == Rect{-odd[p - 1][0], -odd[p - 1][1], 106, 104},
                  "negative odd center uses truncation toward zero");
        }
        auto custom = size(100, 98, 10);
        custom.custom = {23, -41};
        check(image_size_target(b, custom) == Rect{-23, 41, 100, 98}, "custom mode negates point");
        auto base = make_document(100, 80).base;
        TrimPacket tp{{15, 25, 65, 45}, {10, 20}, 0};
        check(trim_document_target(base, tp) == Rect{15, 25, 65, 35}, "literal native carrier-local clipped target");
        check(!can_trim_document(tp), "zero helper state query disables");
        tp.state = -3;
        check(can_trim_document(tp), "any nonzero helper state query enables");
        for (int v : {0, 63, 20001})
            reject([&] { image_size_target(b, size(v, 100)); }, "ImageSize rejects control range before mutation");
        reject(
            [&] {
                auto r = size(100, 100);
                r.width.reference = 0;
                image_size_target(b, r);
            },
            "invalid dimension reference rejects");
        reject([&] { image_size_target(b, size(100, 100, 0)); }, "invalid placement rejects");
        reject(
            [&] {
                auto r = size(100, 100, 10);
                r.custom[0] = std::numeric_limits<int>::min();
                image_size_target(b, r);
            },
            "custom point negation cannot overflow");
        for (int depth : {32, 64}) {
            auto d = fixture(depth);
            history(d);
            auto old_flags = d.data.layers[0].common.flags;
            auto old_plane_flags = d.data.layers[0].planes[0].common.flags;
            auto grid = d.grid;
            auto guide = d.guide;
            auto& p = d.data.layers[0].planes[0];
            const auto raw = *p.raster->tiles.at({1, 1});
            p.common.position = {Length{7, 2, 96}, Length{9, 1, 72}};
            d.data.layers[0].common.position = p.common.position;
            d.set_region_selection(rectangle_selection({4, 5, 17, 19}, {11, 13}, {300, 280}));
            auto req = size(200, 180, 5);
            auto out = d.change_image_size(req);
            check(out.geometry_changed && !out.floating_settled && out.target == Rect{100, 100, 200, 180},
                  "BottomRight mutation publishes actual production geometry");
            check(d.data.base.width() == 200 && d.data.base.height() == 180 && d.data.base.dpi == 144 &&
                      d.data.base.dialog_dpi == 144,
                  "page geometry keeps actual and dialog DPI");
            check(d.data.base.lengths[4] == req.width && d.data.base.lengths[5] == req.height &&
                      d.data.base.lengths[2] == Length{100, 0, 144} && d.data.base.lengths[3] == Length{90, 0, 144},
                  "mode0 current frame copies dimensions and integer centers");
            check(d.modified() && !d.can_undo() && !d.can_redo(),
                  "geometry success dirties and clears both history directions");
            check(d.data.layers[0].common.flags == old_flags &&
                      d.data.layers[0].planes[0].common.flags == old_plane_flags,
                  "hidden busy and selection flags are visited but preserved");
            check(d.grid == grid && d.guide == guide, "geometry preserves document-owned Grid and Guide");
            auto expected_carrier = cleared_selection({}, {200, 180});
            expected_carrier.carrier_dpi = 144;
            check(d.region_selection == expected_carrier && !d.has_floating_selection(),
                  "geometry replaces selected helper with empty new-page carrier at actual document DPI");
            const auto& r = *d.data.layers[0].planes[0].raster;
            const auto& target = *r.tiles.at({0, 0});
            const int bytes = depth / 8;
            const auto source_index = (std::size_t(270 % 256) * 256 + 260 % 256) * bytes;
            const auto dest_index = (std::size_t(170) * 256 + 160) * bytes;
            check(
                std::equal(raw.begin() + source_index, raw.begin() + source_index + bytes, target.begin() + dest_index),
                "hidden alpha-zero channels copied without alpha skip or quantization");
            check(d.data.layers[0].common.position == std::array<Length, 2>{{{7, 2, 96}, {9, 1, 72}}} &&
                      d.data.layers[0].planes[0].common.position == d.data.layers[0].common.position,
                  "native crop does not normalize typed Common.position");
        }
        for (int depth : {32, 64}) {
            auto data = make_document(512, 512, depth);
            Document d(std::move(data));
            auto req = size(256, 256);
            d.change_image_size(req);
            const auto& r = *d.data.layers[0].planes[0].raster;
            check((depth == 32 ? r.tiles.empty() : r.tiles.size() == 1),
                  "32 aligned absent whole block stays sparse while64 Copy materializes it");
            if (depth == 64) {
                const auto& tile = *r.tiles.at({0, 0});
                check(tile[0] == 255 && tile[5] == 255 && tile[6] == 0 && tile[7] == 0,
                      "64 default fill is full-word transparent white");
            }
            auto partial = make_document(100, 100, depth);
            Document q(std::move(partial));
            q.change_image_size(size(120, 120));
            const auto& rr = *q.data.layers[0].planes[0].raster;
            check(rr.tiles.size() == 1, "missing partial source block is materialized by mode1");
            const auto& tile = *rr.tiles.begin()->second;
            check(tile[0] == 255 && tile[depth / 8 - 1] == 0, "exposed and absent raw words use transparent white");
        }
        {
            auto data = make_document(160, 160);
            auto& pl = data.layers[0].planes[0];
            pl.common.width = pl.common.height = 80;
            pl.common.resolution = 72;
            pl.raster = Raster(80, 80, 32, 72);
            auto& r = *pl.raster;
            r.set_pixel(79, 79, Pixel::rgba8(10, 20, 30));
            auto bytes = r.tiles.begin()->second;
            (*bytes)[200000] = 0x77;
            Document d(std::move(data));
            d.change_image_size(size(161, 161));
            check(*d.data.layers[0].planes[0].raster->tiles.begin()->second == *bytes,
                  "same-plane-size fast CopyAll retains full latent tile tail");
        }
        {
            auto d = fixture();
            d.data.layers[0].common.x = 5;
            d.data.layers[0].common.y = 7;
            auto& p = d.data.layers[0].planes[0];
            p.common.resolution = 72;
            p.common.width = 150;
            p.common.height = 140;
            p.raster = Raster(150, 140, 32, 72);
            p.raster->set_pixel(5, 9, Pixel::rgba8(100, 2, 3));
            auto out = d.trim_document(TrimPacket{{15, 25, 65, 45}, {10, 20}, 0});
            check(out.geometry_changed && out.target == Rect{15, 25, 65, 45},
                  "forced zero-state worker executes target without query recheck");
            check(d.data.layers[0].common.x == 0 && d.data.layers[0].common.y == 0 &&
                      d.data.layers[0].planes[0].common.position[0].value == 0,
                  "ordinary root current point reset only");
            const auto& q = d.data.layers[0].planes[0];
            check(q.common.width == 32 && q.common.height == 22 && q.raster->pixel(0, 0) == Pixel::rgba8(100, 2, 3),
                  "plane DPI truncates all four signed local edges independently");
        }
        {
            auto d = fixture();
            auto layer = d.data.layers[0];
            layer.family = 0x40001000;
            layer.common.width = layer.common.height = 0;
            layer.common.x = 13;
            layer.common.y = -7;
            layer.planes.clear();
            Plane p;
            p.family = 0x40001008;
            p.common.resolution = 144;
            p.common.width = p.common.height = 0;
            p.common.depth = 0;
            p.specific = encode_frame_parameters({{3, 5}, 123.5, 17}, Bytes{0xba, 0xdc});
            p.suffix = {0xff};
            layer.planes.push_back(p);
            d.data.layers.push_back(layer);
            d.data.base.frame_mode = 1;
            const auto base_before = d.data.base;
            d.change_image_size(size(200, 180));
            const auto& frame = d.data.layers[1];
            check(frame.common.x == 13 && frame.common.y == -7 && frame.common.width == 200 &&
                      frame.common.height == 180,
                  "Frame root preserves old outer point while resized");
            check(frame.planes[0].common.width == 200 && frame.planes[0].common.height == 180 &&
                      frame.planes[0].specific == p.specific && frame.planes[0].suffix == p.suffix,
                  "Frame child crop only replaces common dimensions, not parameter payload");
            check(d.data.base.lengths[2] == base_before.lengths[2] && d.data.base.lengths[4] == base_before.lengths[4],
                  "nonzero frame mode retains current frame and origin lengths");
        }
        {
            auto d = fixture();
            auto req = size(200, 180);
            req.width = {100, 0, 72};
            req.height = {1.25, 3, 19};
            d.change_image_size(req);
            check(d.data.base.lengths[0] == req.width && d.data.base.lengths[1] == req.height &&
                      d.data.base.lengths[4] == req.width,
                  "ImageSize stores supplied units and reference verbatim");
            check(d.data.base.lengths[14] == Length{300, 0, 144} && d.data.base.lengths[15] == Length{280, 0, 144},
                  "ImageSize leaves independent resolution-dialog lengths untouched");
            d.trim_document(TrimPacket{{3, 7, 100, 90}, {0, 0}, 2});
            check(d.data.base.lengths[0] == Length{100, 0, 144} && d.data.base.lengths[1] == Length{90, 0, 144},
                  "Trim writes pixel-canonical dimensions at unchanged DPI");
        }
        {
            auto d = fixture();
            history(d);
            const auto before = state(d);
            check(!d.change_image_size(size(300, 280, 10)).geometry_changed && same(state(d), before),
                  "equal dimensions ignore target origin and preserve history/dirty");
            check(!d.trim_document(TrimPacket{{-10, 0, 300, 280}, {10, 0}, 2}).geometry_changed &&
                      same(state(d), before),
                  "same-size shifted Trim no-op before any participant");
            check(!d.trim_document(TrimPacket{{800, 800, 2, 2}, {0, 0}, 2}).geometry_changed && same(state(d), before),
                  "empty Trim no-op leaves all state");
            check(!d.change_image_size(size(200, 180), false).geometry_changed && same(state(d), before),
                  "headless declined confirmation leaves all state");
            std::stop_source stop;
            stop.request_stop();
            reject([&] { d.change_image_size(size(200, 180), true, stop.get_token()); },
                   "pre-cancelled geometry rejects");
            check(same(state(d), before), "pre-cancel has no publication");
        }
        {
            auto d = fixture();
            d.set_region_selection(rectangle_selection({0, 0, 3, 3}));
            d.data.layers[0].common.flags[1] = 1;
            d.data.layers[0].common.flags[0] = 1;
            d.data.layers[0].planes[0].common.flags[1] = 1;
            d.data.layers[0].planes[0].common.flags[0] = 1;
            d.begin_floating_selection_move("capture");
            check(d.has_floating_selection(), "fixture has actual live floating pixels");
            auto before = state(d);
            check(!d.trim_document(TrimPacket{{800, 0, 1, 1}, {0, 0}, 2}).floating_settled && same(state(d), before),
                  "empty Trim does not settle floating prelude");
            d.data.layers.push_back(Layer{});
            d.data.layers.back().family = 0x22100000;
            before = state(d);
            reject([&] { d.change_image_size(size(200, 180)); },
                   "unsupported late root rejects entire candidate including floating finalization");
            check(same(state(d), before),
                  "unsupported late root preserves live floating and both history directions atomically");
            d.data.layers.pop_back();
            auto out = d.change_image_size(size(300, 280));
            check(!out.geometry_changed && out.floating_settled && !d.has_floating_selection() && d.can_undo(),
                  "accepted equal-size ImageSize publishes only floating prelude history");
        }
        for (auto family : {0x40000800u, 0x48040800u}) {
            auto d = fixture();
            auto l = d.data.layers[0];
            l.family = family;
            l.common.width = l.common.height = 0;
            l.common.x = -19;
            l.common.y = 21;
            l.planes.clear();
            Plane p;
            p.family = 0x40000004;
            p.common.resolution = 144;
            p.common.width = p.common.height = 0;
            p.common.depth = 0;
            p.specific = {0, 0, 0, 0, 0xff, 0xaa};
            p.suffix = {1, 2, 3};
            l.planes.push_back(p);
            d.data.layers.push_back(l);
            d.change_image_size(size(200, 180));
            const auto& result = d.data.layers[1];
            check(result.common.x == -19 && result.common.y == 21 && result.common.width == 200 &&
                      result.common.height == 180,
                  "both Text roots preserve outer current point");
            check(result.planes[0].specific == p.specific && result.planes[0].suffix == p.suffix &&
                      result.planes[0].common.width == 200,
                  "TextPlane basic crop resizes carrier only, preserving raw text payload");
        }
        for (double reference : {0.0, -1.0, std::bit_cast<double>(0x7ff8123456789012ull)}) {
            auto data = make_document(100, 80);
            data.base.lengths[4].reference = 72;
            Document d(std::move(data));
            auto request = size(113, 80);
            request.width = {2, 1, reference};
            d.change_image_size(request);
            check(d.data.base.width() == 113 && d.data.base.lengths[0].value == 2 && d.data.base.lengths[0].unit == 1 &&
                      d.data.base.lengths[0].reference == 144,
                  "native Length assignment keeps page's old reference when source not>0");
            check(d.data.base.lengths[4].value == 2 && d.data.base.lengths[4].unit == 1 &&
                      d.data.base.lengths[4].reference == 72,
                  "native Length assignment independently retains each current-frame reference");
        }
        {
            auto d = fixture();
            auto request = size(200, 180);
            request.width = {200, 1, std::bit_cast<double>(0x7ff0000000000001ull)};
            const auto before = state(d);
            reject([&] { d.change_image_size(request); },
                   "signaling NaN request reference rejects before native comparison");
            check(same(state(d), before), "signaling NaN reference rejection is atomic");
        }
        for (int divisor : {41, 49}) {
            auto data = make_document(200, 200);
            auto& l = data.layers[0];
            l.common.resolution = divisor;
            auto& p = l.planes[0];
            p.common.resolution = 1;
            p.common.width = p.common.height = 10;
            p.raster = Raster(10, 10, 32, 1);
            p.raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
            p.raster->set_pixel(1, 0, Pixel::rgba8(4, 5, 6));
            Document d(std::move(data));
            d.trim_document(TrimPacket{{divisor, 0, divisor * 2, divisor * 2}, {0, 0}, 2});
            const auto& r = *d.data.layers[0].planes[0].raster;
            check(divisor == 41 ? r.width == 2 && r.height == 2 && r.pixel(0, 0) == Pixel::rgba8(4, 5, 6)
                                : r.width == 2 && r.height == 1 && r.pixel(0, 0) == Pixel::rgba8(1, 2, 3),
                  "PC53 division then multiplication literals distinguish1/41 and1/49 boundaries");
        }
        {
            auto data = make_document(200, 200);
            auto& l = data.layers[0];
            l.common.resolution = 49;
            auto& p = l.planes[0];
            p.common.resolution = 1;
            p.common.width = p.common.height = 10;
            p.raster = Raster(10, 10, 32, 1);
            p.raster->set_pixel(0, 0, Pixel::rgba8(1, 2, 3));
            Document d(std::move(data));
            d.trim_document(TrimPacket{{-49, 0, 196, 98}, {49, 0}, 2});
            const auto& r = *d.data.layers[0].planes[0].raster;
            check(r.width == 2 && r.height == 1 && r.pixel(0, 0) == Pixel::rgba8(1, 2, 3),
                  "PC53 negative49 truncates to0 while positive147 truncates to2");
        }
        for (int depth : {1, 2, 8, 16, 24}) {
            auto data = make_document(100, 100, depth);
            auto& r = *data.layers[0].planes[0].raster;
            auto tile = std::make_shared<Bytes>(r.tile_bytes(), 0);
            if (depth == 1)
                (*tile)[0] = 0xa5;
            else if (depth == 2)
                (*tile)[0] = 0x1b;
            else if (depth == 8)
                (*tile)[1] = 0x23;
            else if (depth == 16) {
                (*tile)[2] = 0x7f;
                (*tile)[3] = 0x23;
            } else {
                (*tile)[3] = 0xa1;
                (*tile)[4] = 0xb2;
                (*tile)[5] = 0xc3;
            }
            r.tiles[{0, 0}] = tile;
            Document d(std::move(data));
            auto request = size(64, 64, 10);
            request.custom = {-1, 0};
            d.change_image_size(request);
            const auto& cropped = *d.data.layers[0].planes[0].raster->tiles.at({0, 0});
            if (depth == 1)
                check(cropped[0] == 0x4a, "MSB one-bit crop uses exact non-byte-aligned source samples");
            else if (depth == 2)
                check(cropped[0] == 0x2c, "MSB two-bit unaligned crop normalizes undefined1 via fast getter");
            else if (depth == 8)
                check(cropped[0] == 0x23, "eight-bit crop copies raw byte without color conversion");
            else if (depth == 16)
                check(cropped[0] == 0x7f && cropped[1] == 0x23,
                      "sixteen-bit native two-byte sample survives exact Get/Set transport");
            else
                check(cropped[0] == 0xa1 && cropped[1] == 0xb2 && cropped[2] == 0xc3,
                      "24-bit crop copies all three latent bytes");
            check(d.data.layers[0].planes[0].raster->color_order == (depth == 24 ? 4 : 0),
                  "low-depth native color order remains unchanged");
            Document absent(make_document(512, 512, depth));
            absent.change_image_size(size(256, 256));
            const auto& output = *absent.data.layers[0].planes[0].raster;
            check(depth == 16 || depth == 24 ? output.tiles.size() == 1 : output.tiles.empty(),
                  "same-format sparse fast path differs by packed/byte versus common16/24 Copy");
            if (depth == 16)
                check((*output.tiles.begin()->second)[0] == 0 && (*output.tiles.begin()->second)[1] == 0,
                      "16-bit missing source uses native raw default zero");
            if (depth == 24)
                check((*output.tiles.begin()->second)[0] == 255 && (*output.tiles.begin()->second)[2] == 255,
                      "24-bit missing source uses native raw default white");
            auto saved = decode_cel(encode_cel(d.data));
            check(saved.layers[0].planes[0].raster->depth == depth &&
                      (*saved.layers[0].planes[0].raster->tiles.at({0, 0}))[0] == cropped[0],
                  "native CEL roundtrip retains cropped packed/raw samples");
        }
        for (int depth : {1, 2, 8, 16, 24, 32, 64})
            for (bool present : {false, true}) {
                auto data = make_document(255, 1, depth);
                auto& r = *data.layers[0].planes[0].raster;
                if (present)
                    r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0);
                Document d(std::move(data));
                auto request = size(257, 64, 10);
                request.custom = {1, 0};
                d.change_image_size(request);
                const auto& output = *d.data.layers[0].planes[0].raster;
                const bool expected = present ? (depth == 1 || depth == 2 || depth == 8 || depth == 32)
                                              : (depth == 8 || depth == 16 || depth == 24 || depth == 64);
                check(output.tiles.contains({1, 0}) == expected,
                      "native Copy's final NextX allocates only its proven per-depth/presence branches");
            }
        for (int depth : {1, 2, 8, 16, 24, 32, 64})
            for (bool present : {false, true}) {
                auto data = make_document(1, 255, depth);
                auto& r = *data.layers[0].planes[0].raster;
                if (present)
                    r.tiles[{0, 0}] = std::make_shared<Bytes>(r.tile_bytes(), 0);
                Document d(std::move(data));
                auto request = size(64, 257, 10);
                request.custom = {0, 1};
                d.change_image_size(request);
                const auto& output = *d.data.layers[0].planes[0].raster;
                check(output.tiles.contains({0, 1}) == (depth == 1 || depth == 2 || depth == 32),
                      "aligned bit/32 row Copy final NextY preserves its extra native backing tile");
            }
        {
            auto data = make_document(100, 100, 8);
            data.layers[0].planes[0].raster->color_order = 3;
            Document d(std::move(data));
            reject([&] { d.change_image_size(size(90, 90)); },
                   "unsupported palette/color-order profile rejects rather than remapping");
        }

        {
            auto d = fixture();
            auto alias = d.data.layers[0].planes[0].raster->tiles.begin()->second;
            mutable_alias = alias.get();
            tile_allocations = 0;
            mutate_at = 3;
            reject([&] { d.change_image_size(size(200, 180)); },
                   "caller deep mutable alias invalidates prepared candidate");
            mutate_at = 0;
            mutable_alias = nullptr;
            check(d.data.base.width() == 300 && (*alias)[0] != 255 && !d.can_undo() && !d.modified(),
                  "stale alias rejection preserves foreign bytes without geometry publication");
        }
        {
            auto d = fixture();
            auto before = state(d);
            std::stop_source stop;
            stop_on_tile = &stop;
            tile_allocations = 0;
            mutate_at = 3;
            reject([&] { d.change_image_size(size(200, 180), true, stop.get_token()); },
                   "stop during output preparation cancels");
            mutate_at = 0;
            stop_on_tile = nullptr;
            check(same(state(d), before), "mid-preparation stop discards all candidates");
        }
        {
            auto d = fixture();
            auto& r = *d.data.layers[0].planes[0].raster;
            r.tiles[{5, 5}] = std::make_shared<Bytes>(r.tile_bytes());
            const auto generation = d.state_generation();
            reject([&] { d.change_image_size(size(200, 180)); }, "out-of-bounds storage rejects");
            check(d.state_generation() == generation && d.data.base.width() == 300,
                  "malformed tile failure has no geometry publication");
        }
        for (int mode : {1, 2, 3, 4}) {
            auto d = fixture();
            const auto generation = d.state_generation();
            const auto selected_generation = d.region_selection_generation();
            reentrant_document = &d;
            mutation_mode = mode;
            tile_allocations = 0;
            mutate_at = 3;
            reject([&] { d.change_image_size(size(200, 180)); },
                   "runtime mutation during preparation invalidates private candidate");
            mutate_at = 0;
            reentrant_document = nullptr;
            check(d.data.base.width() == 300 && d.state_generation() == generation && !d.modified(),
                  "stale runtime keeps geometry unpublished");
            check(mode == 1   ? d.region_selection_generation() == selected_generation + 1
                  : mode == 2 ? d.grid.origin[0] == 317
                  : mode == 3 ? !d.guide.enabled
                              : d.data.layers[0].runtime_vector_high_water[1] == 63,
                  "stale geometry preserves newly published or directly changed runtime including allocator H");
        }
        {
            auto data = make_document(100, 100);
            auto& l = data.layers[0];
            l.common.x = 20;
            l.common.y = 41;
            auto& p = l.planes[0];
            p.common.width = p.common.height = 50;
            p.common.resolution = 72;
            p.raster = Raster(50, 50, 32, 72);
            p.raster->set_pixel(0, 0, Pixel::rgba8(3, 5, 7));
            Document d(std::move(data));
            d.change_image_size(size(64, 64, 9));
            const auto& r = *d.data.layers[0].planes[0].raster;
            check(r.width == 32 && r.height == 31 && r.pixel(1, 11) == Pixel::rgba8(3, 5, 7),
                  "negative half plane edges truncate toward zero independently");
        }
        sweep(false);
        sweep(true);
        {
            int cancelled{};
            for (long allocation = 0; allocation < 150; ++allocation) {
                Document d(make_document(100, 100));
                d.data.layers[0].common.flags[2] = 1;
                d.data.layers[0].planes[0].common.flags[2] = 1;
                d.data.layers[0].planes[0].raster->set_pixel(1, 1, Pixel::rgba8(1, 2, 3));
                d.set_region_selection(rectangle_selection({0, 0, 2, 2}));
                check(d.begin_floating_selection_move("capture for late cancellation"),
                      "late cancellation fixture captures actual floating pixels");
                const auto before = state(d);
                std::stop_source stopping;
                stop_on_allocation = &stopping;
                stop_after = allocation;
                bool failed{};
                try {
                    d.change_image_size(size(80, 80), true, stopping.get_token());
                } catch (const std::exception&) {
                    failed = true;
                }
                stop_after = -1;
                stop_on_allocation = nullptr;
                if (stopping.stop_requested()) {
                    ++cancelled;
                    check(
                        failed && same(state(d), before),
                        "cancellation at every preparation allocation, including final stale comparison, preserves all state");
                } else {
                    check(!failed && d.data.base.width() == 80 && cancelled > 0,
                          "late cancellation sweep reaches successful uncancelled publication");
                    break;
                }
            }
        }
        {
            auto d = fixture();
            d.data.layers[0].common.flags[0] = 1;
            d.data.layers[0].common.flags[1] = 1;
            d.data.layers[0].planes[0].common.flags[0] = 1;
            d.data.layers[0].planes[0].common.flags[1] = 1;
            d.set_region_selection(rectangle_selection({0, 0, 2, 2}));
            d.begin_floating_selection_move("float before trim");
            auto out = d.trim_document(TrimPacket{{0, 0, 200, 180}, {0, 0}, 2});
            check(out.geometry_changed && out.floating_settled && !d.has_floating_selection() && !d.can_undo(),
                  "successful Trim settles float then clears even its preceding history");
        }
        {
            auto d = fixture();
            auto req = size(200, 180);
            req.width = {100, 0, 72};
            d.change_image_size(req);
            auto dir = std::filesystem::temp_directory_path() /
                       std::filesystem::path("retas-geometry-" + std::to_string(getpid()));
            std::filesystem::create_directory(dir);
            auto file = dir / "geometry.cel";
            d.save(file);
            auto loaded = decode_cel(read_file(file));
            check(loaded.base.lengths[0] == req.width && loaded.base.lengths[1] == req.height &&
                      loaded.layers[0].planes[0].raster->width == 200,
                  "production CEL save/reopen retains supplied typed dimensions and cropped storage");
            check(!d.modified() && d.can_save_exact(),
                  "successful save adopts new content baseline and clears geometry dirty counter");
            std::filesystem::remove_all(dir);
        }
        std::cout << checks << " Document geometry contract checks passed\n";
    } catch (const std::exception& e) {
        fail_after = -1;
        mutate_at = 0;
        std::cerr << e.what() << '\n';
        return 1;
    }
}
