#include "retas/document.hpp"
#include "retas/fill.hpp"
#include "retas/floating.hpp"
#include "retas/layer_plane.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>
using namespace retas;
namespace {
int checks{};
long fail_after = -1;
std::stop_source* cancel_on_tile{};
Document* change_selection_on_tile{};
std::size_t publish_size{};
std::stop_source* publish_cancel{};
Document* publish_change{};
bool tile_seen{}, publish_fired{}, forbid_tile{}, attempted_tile{};
BinaryMask* mutate_mask_on_tile{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool bad{};
    try {
        f();
    } catch (const std::exception&) {
        bad = true;
    }
    check(bad, why);
}
Document document(int w = 257, int h = 257) {
    return Document(make_document(w, h));
}
const Layer& added(const Document& d) {
    return d.data.layers.back();
}
const Raster& image(const Document& d) {
    return *added(d).planes[0].raster;
}
unsigned byte(const Raster& r, TileCoord tile, std::size_t offset) {
    return r.tiles.at(tile)->at(offset);
}
bool selected(const Raster& r, int x, int y) {
    return r.pixel(x, y).a != 0;
}
void fresh() {
    for (auto bounds : {Rect{-2, -1, 4, 2}, Rect{255, 255, 2, 1}, Rect{256, 256, 1, 1}, Rect{8, 4, 0, 1}}) {
        auto d = document();
        d.set_region_selection(rectangle_selection(bounds, {}, {257, 257}));
        const auto source = d.region_selection;
        check(d.selection_to_layer("selection layer"),
              "active rectangle creates a selection layer even for no selected bits");
        const auto& l = added(d);
        const auto& p = l.planes[0];
        const auto& r = image(d);
        check(l.family == 0x10008000 && l.common.width == 257 && l.common.height == 257 && l.common.depth == 1 &&
                  l.common.resolution == 144 && l.common.opacity == 50 && l.common.opacity_mode == 1 &&
                  l.common.color == 0,
              "canonical selection layer clones carrier geometry and density50/mode1");
        check(l.common.position == std::array{Length{0, -1, 0}, Length{0, -1, 0}} &&
                  l.common.flags == std::array<std::int32_t, 5>{0, 1, 1, 0, 0},
              "selection carrier retains null typed positions and normal bound-host selection markers");
        check(l.planes.size() == 1 && l.current_plane == 0 && p.family == 0x10000001 && p.common.depth == 1 &&
                  p.common.opacity == 100 && p.common.opacity_mode == 1 && p.common.color == 0xffff00007fff0000ull &&
                  p.common.flags == std::array<std::int32_t, 5>{0, 1, 1, 0, 1},
              "binary child retains fixed-green material and current/selected status");
        check(d.region_selection == source && d.modified() && d.can_undo() && d.data.current_layer == 1,
              "single AddLayer dirties content and preserves live selection");
        if (bounds.x == -2)
            check(r.tiles.size() == 1 && byte(r, {0, 0}, 0) == 0xc0,
                  "negative rectangle clips to carrier and uses native MSB bits");
        else if (bounds.x == 255)
            check(r.tiles.size() == 2 && byte(r, {0, 0}, 8191) == 1 && byte(r, {1, 0}, 8160) == 0x80 &&
                      !r.tiles.contains({0, 1}) && !r.tiles.contains({1, 1}),
                  "partial final row creates no terminal cursor tile");
        else if (bounds.x == 256) {
            check(r.tiles.size() == 1 && byte(r, {1, 1}, 0) == 0x80, "one-pixel edge has one present block");
            for (std::size_t i = 1; i < 8192; ++i)
                check(byte(r, {1, 1}, i) == 0, "fresh physical edge padding stays zero");
        } else
            check(r.tiles.empty(), "empty rectangle creates a layer with absent backing");
    }
    auto d = document(300, 270);
    d.set_region_selection(full_selection(300, 270, {}, {257, 257}));
    check(d.selection_to_layer("all"), "lazy canonical FullPlane reconstructs page intersected with carrier");
    const auto& r = image(d);
    check(r.width == 257 && r.height == 257 && r.tiles.size() == 4 && selected(r, 256, 256) &&
              byte(r, {1, 1}, 0) == 0x80 && byte(r, {1, 1}, 1) == 0,
          "FullPlane hit infinity never fills physical edge padding");
    d = document();
    d.set_region_selection(rectangle_selection({0, 0, 256, 256}, {}, {257, 257}));
    d.selection_to_layer("full block");
    check(image(d).tiles.size() == 1 && std::all_of(image(d).tiles.at({0, 0})->begin(),
                                                    image(d).tiles.at({0, 0})->end(), [](auto b) { return b == 255; }),
          "complete nominal tile fills8192bytes without allocating neighbors");
}
void physical() {
    for (auto state : {SelectionLayerState::FullPlane, SelectionLayerState::Rectangle, SelectionLayerState::Mask,
                       SelectionLayerState::VectorIndicated}) {
        auto d = document(64, 32);
        auto mask = std::make_shared<BinaryMask>(513, 257);
        mask->set(1, 1);
        mask->set(511, 255);
        mask->set(512, 256);
        mask->materialize_block(0, 1);
        RegionSelection s;
        s.state = state;
        s.bounds = {9, 8, 2, 2};
        s.origin = {-17, 6};
        s.mask = mask;
        s.carrier_size = {513, 257};
        s.carrier_dpi = 288;
        s.vector_flags = 0x12345678;
        auto vector = std::make_shared<Layer>();
        vector->opaque = true;
        vector->opaque_record = {0xff};
        s.vector_cache = vector;
        s.vector_cache_origin = {999, -999};
        d.set_region_selection(s);
        const auto before = d.region_selection;
        check(d.selection_to_layer("physical"),
              "all active states copy actual bitmap rather than bounds or indication cache");
        const auto& l = added(d);
        const auto& r = image(d);
        check(l.common.x == -17 && l.common.y == 6 && l.common.width == 513 && l.common.height == 257 &&
                  l.common.resolution == 288 && r.resolution == 288 && r.depth == 1,
              "carrier WH/rawXY/actual DPI remain independent of page");
        check(r.tiles.size() == 4 && r.tiles.contains({0, 0}) && r.tiles.contains({1, 0}) && r.tiles.contains({0, 1}) &&
                  r.tiles.contains({2, 1}) && !r.tiles.contains({1, 1}),
              "CopyAll retains missing, present-zero and present-live blocks");
        check(selected(r, 1, 1) && selected(r, 511, 255) && selected(r, 512, 256) && !selected(r, 9, 8) &&
                  byte(r, {1, 0}, 8191) == 1 && byte(r, {2, 1}, 0) == 0x80,
              "bits outside bounds survive without tight crop or DPI resampling");
        check(std::all_of(r.tiles.at({0, 1})->begin(), r.tiles.at({0, 1})->end(), [](auto b) { return b == 0; }) &&
                  d.region_selection == before,
              "zero block and full selection state survive export");
        mask->set(1, 1, false);
        check(selected(r, 1, 1), "exported offscreen owns an independent snapshot");
        const auto wire = encode_cel(d.data);
        auto reopened = decode_cel(wire);
        const auto& rr = *reopened.layers.back().planes[0].raster;
        check(rr.tiles.size() == 3 && !rr.tiles.contains({0, 1}) && selected(rr, 1, 1) && selected(rr, 511, 255) &&
                  selected(rr, 512, 256),
              "Canonical CEL keeps selected bits while its separate Optimize removes an all-zero block");
        d.data.dga = true;
        reopened = decode_cel(encode_cel(d.data));
        check(reopened.dga && reopened.layers.back().family == 0x10008000 &&
                  selected(*reopened.layers.back().planes[0].raster, 512, 256),
              "DGA retains exported selection layer coverage");
    }
}
void history() {
    auto data = make_document(8, 8);
    data.layers.resize(4, data.layers[0]);
    data.current_layer = 0;
    for (std::size_t i = 0; i < 4; ++i)
        data.layers[i].common.flags[2] = i == 0;
    Document d(data);
    d.set_region_selection(rectangle_selection({1, 1, 2, 2}));
    check(d.selection_to_layer("append") && d.data.layers.size() == 5 && d.data.current_layer == 4,
          "export appends instead of inserting beside current layer");
    const auto identity = added(d).common.runtime_identity;
    auto tile = image(d).tiles.begin()->second;
    d.data.layers.back().common.name = ascii("later name");
    d.set_region_selection(rectangle_selection({5, 5, 1, 1}));
    const auto newer = d.region_selection;
    d.undo();
    check(d.data.layers.size() == 4 && d.data.current_layer == 3 && d.region_selection == newer && !d.can_undo() &&
              !d.modified(),
          "one AddLayer undo selects last old layer and retains newer selection");
    d.redo();
    check(d.data.layers.size() == 5 && d.data.current_layer == 4 && added(d).common.runtime_identity == identity &&
              added(d).common.name == ascii("later name") && image(d).tiles.begin()->second == tile &&
              d.region_selection == newer && d.modified(),
          "redo returns same object and backing without a document snapshot");
    auto f = document(8, 8);
    f.data.layers[0].common.flags[2] = f.data.layers[0].planes[0].common.flags[2] = 1;
    f.data.layers[0].planes[0].raster->set_pixel(2, 2, Pixel::rgba8(255, 0, 0));
    f.set_region_selection(full_selection(8, 8));
    f.begin_floating_selection_move("capture");
    f.move_floating_selection(2, 1);
    const auto floating = f.floating_selection();
    const auto selection = f.region_selection;
    const auto source = encode_cel(f.data);
    check(f.selection_to_layer("floating export") && f.floating_selection() == floating &&
              f.region_selection == selection,
          "export never settles or replaces live floating content");
    f.undo();
    check(f.floating_selection() == floating && f.region_selection == selection && encode_cel(f.data) == source,
          "AddLayer undo leaves floating source and selection untouched");
    f.redo();
    f.finalize_floating_selection();
    check(f.data.layers[0].planes[0].raster->pixel(4, 3) == Pixel::rgba8(255, 0, 0),
          "later floating writeback reaches original layer");
    auto independent = document(8, 8);
    independent.data.current_layer = -1;
    independent.data.layers[0].current_plane = -1;
    independent.set_region_selection(rectangle_selection({1, 1, 1, 1}));
    check(independent.selection_to_layer("independent") && independent.data.current_layer == 1,
          "export never resolves current artwork layer or plane");
}
void failures() {
    auto d = document();
    d.region_selection = cleared_selection();
    d.region_selection.carrier_dpi = -1;
    check(!d.selection_to_layer("none") && !d.can_undo() && !d.modified(),
          "cleared state rejects before inspecting unused carrier metadata");
    for (int field : {0, 1, 2, 3, 4, 5, 6}) {
        d = document();
        auto s = rectangle_selection({1, 1, 2, 2});
        if (field == 0)
            s.state = SelectionLayerState(99);
        if (field == 1)
            s.state = SelectionLayerState::Mask;
        if (field == 2) {
            s.state = SelectionLayerState::VectorIndicated;
            s.vector_cache = std::make_shared<Layer>();
        }
        if (field == 3)
            s.carrier_dpi = std::numeric_limits<double>::infinity();
        if (field == 4)
            s.carrier_size = {INT32_MAX, INT32_MAX};
        if (field == 5)
            s.origin = {INT32_MAX, 0};
        if (field == 6)
            s.bounds.width = -1;
        d.set_region_selection(s);
        const auto wire = encode_cel(d.data);
        rejects([&] { d.selection_to_layer("invalid"); }, "unsafe carrier rejects before structural publication");
        check(encode_cel(d.data) == wire && !d.can_undo() && !d.modified(),
              "invalid export preserves artwork/history/dirty");
    }
    for (auto s : {full_selection(257, 257, {1, 0}), full_selection(2, 2)}) {
        d = document();
        d.set_region_selection(s);
        rejects([&] { d.selection_to_layer("noncanonical lazy all"); },
                "lazy FullPlane needs origin0/page bounds or actual backing");
    }
    d = document();
    d.set_region_selection(rectangle_selection({0, 0, 257, 257}));
    const auto source = d.region_selection;
    const auto wire = encode_cel(d.data);
    std::stop_source early;
    early.request_stop();
    rejects([&] { d.selection_to_layer("stop", early.get_token()); }, "pre-cancelled export publishes no layer");
    std::stop_source late;
    cancel_on_tile = &late;
    rejects([&] { d.selection_to_layer("late", late.get_token()); },
            "actual tile allocation cancellation prevents publication");
    cancel_on_tile = nullptr;
    check(late.stop_requested() && d.region_selection == source && encode_cel(d.data) == wire && !d.can_undo(),
          "late cancellation fires without changing source/history");
    change_selection_on_tile = &d;
    rejects([&] { d.selection_to_layer("stale"); }, "newer selection during preparation rejects stale output");
    change_selection_on_tile = nullptr;
    check(d.region_selection.bounds == Rect{3, 4, 1, 1} && encode_cel(d.data) == wire && !d.can_undo(),
          "newer selection survives rejected export");
    d = document();
    d.set_region_selection(rectangle_selection({0, 0, 257, 257}));
    for (long n : {0, 1, 4, 8}) {
        fail_after = n;
        bool failed{};
        try {
            d.selection_to_layer("alloc");
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        fail_after = -1;
        check(failed && encode_cel(d.data) == wire && !d.can_undo() && !d.modified(),
              "allocation failure preserves artwork and history");
    }
    for (auto size : {2 * sizeof(Layer), std::size_t(1024)}) {
        d = document();
        d.set_region_selection(rectangle_selection({0, 0, 257, 257}));
        const std::string label(1023, 'x');
        std::stop_source final_stop;
        publish_size = size;
        publish_cancel = &final_stop;
        tile_seen = publish_fired = false;
        rejects([&] { d.selection_to_layer(label, final_stop.get_token()); },
                "cancellation during final structural or history-label preparation precedes publication");
        publish_size = 0;
        publish_cancel = nullptr;
        check(publish_fired && final_stop.stop_requested() && encode_cel(d.data) == wire && !d.can_undo(),
              "real final-preparation allocation stop fires with no AddLayer history");
        publish_size = size;
        publish_change = &d;
        tile_seen = publish_fired = false;
        rejects([&] { d.selection_to_layer(label); },
                "selection replacement during final structural preparation rejects stale payload");
        publish_size = 0;
        publish_change = nullptr;
        check(publish_fired && d.region_selection.bounds == Rect{3, 4, 1, 1} && encode_cel(d.data) == wire &&
                  !d.can_undo(),
              "newer selection survives final-window rejection");
    }
    d = document(1, 1);
    d.set_region_selection(rectangle_selection({0, 0, 100000, 1280}, {}, {100000, 1280}));
    forbid_tile = true;
    attempted_tile = false;
    bool failed{};
    try {
        d.selection_to_layer("allocation failure");
    } catch (const std::bad_alloc&) {
        failed = true;
    }
    forbid_tile = false;
    check(failed && attempted_tile && !d.can_undo() && d.data.layers.size() == 1 && d.region_selection.active(),
          "output tile allocation failure preserves the source mask, stack and history");
    d = document();
    auto mutable_mask = std::make_shared<BinaryMask>(257, 257);
    mutable_mask->set(1, 1);
    d.set_region_selection({SelectionLayerState::Mask, {1, 1, 1, 1}, {}, mutable_mask, {257, 257}});
    mutate_mask_on_tile = mutable_mask.get();
    rejects([&] { d.selection_to_layer("changed physical bits"); },
            "physical source mutation during output allocation rejects stale bitmap");
    mutate_mask_on_tile = nullptr;
    check(mutable_mask->test(9, 9) && !d.can_undo() && encode_cel(d.data) == wire,
          "new physical source bits survive stale export rejection");
    d.set_region_selection(rectangle_selection({0, 0, 257, 257}));
    d.selection_to_layer("redo branch");
    d.undo();
    check(d.can_redo(), "export creates AddLayer redo");
    std::stop_source stop;
    stop.request_stop();
    rejects([&] { d.selection_to_layer("cancel with redo", stop.get_token()); }, "cancelled export retains redo");
    check(d.can_redo(), "failed export never truncates redo");
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (n == 8192) {
        attempted_tile = true;
        if (forbid_tile)
            throw std::bad_alloc();
        tile_seen = true;
        if (mutate_mask_on_tile) {
            auto* m = mutate_mask_on_tile;
            mutate_mask_on_tile = nullptr;
            m->set(9, 9);
        }
        if (cancel_on_tile) {
            auto* s = cancel_on_tile;
            cancel_on_tile = nullptr;
            s->request_stop();
        }
        if (change_selection_on_tile) {
            auto* d = change_selection_on_tile;
            change_selection_on_tile = nullptr;
            d->set_region_selection(rectangle_selection({3, 4, 1, 1}));
        }
    }
    if (publish_size && n == publish_size && tile_seen) {
        publish_fired = true;
        publish_size = 0;
        if (publish_cancel)
            publish_cancel->request_stop();
        if (publish_change)
            publish_change->set_region_selection(rectangle_selection({3, 4, 1, 1}));
    }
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
int main() {
    try {
        fresh();
        physical();
        history();
        failures();
        std::cout << checks << " selection layer bridge checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        cancel_on_tile = nullptr;
        change_selection_on_tile = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
