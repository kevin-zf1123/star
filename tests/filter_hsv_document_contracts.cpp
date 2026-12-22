#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <new>

namespace hooks {
long fail = -1, count{};
bool counting{}, fired{};
std::size_t watched{};
std::stop_source* cancel{};
void (*action)(void*){};
void* context{};
void visit(std::size_t n) {
    if (counting)
        ++count;
    if (action) {
        const auto fn = action;
        action = nullptr;
        fn(context);
    }
    if (cancel && n == watched) {
        fired = true;
        cancel->request_stop();
    }
    if (fail == 0) {
        fail = -1;
        throw std::bad_alloc();
    }
    if (fail > 0)
        --fail;
}
}  // namespace hooks
void* operator new(std::size_t n) {
    hooks::visit(n);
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
using namespace retas;
namespace {
int checks{};
constexpr auto kind = FilterKind::Hsv;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
DocumentData source(int depth = 32, int width = 2, int height = 2) {
    auto data = make_document(width, height, depth, 100);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
void put(Raster& image, int x, int y) {
    if (image.depth == 64) {
        image.set_pixel(x, y, {27756, 63736, 49344, 1});
        return;
    }
    if (image.depth == 32) {
        image.set_pixel(x, y, Pixel::rgba8(108, 248, 192, 0));
        return;
    }
    auto& bytes = image.tiles[{x / 256, y / 256}];
    if (!bytes)
        bytes = std::make_shared<Bytes>(image.tile_bytes(), 0xa5);
    const auto at = (std::size_t(y % 256) * 256 + x % 256) * 3;
    bytes->at(at) = 192;
    bytes->at(at + 1) = 248;
    bytes->at(at + 2) = 108;
}
Pixel mapped(int depth) {
    return depth == 64 ? Pixel{27755, 63736, 49344, 1} : Pixel::rgba8(107, 248, 192, depth == 24 ? 255 : 0);
}
DocumentData sample(int depth = 32, int width = 2, int height = 2) {
    auto data = source(depth, width, height);
    put(*data.active_plane()->raster, 0, 0);
    return data;
}
void admission_and_modes() {
    for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
        auto data = sample();
        data.layers[0].family = family;
        check(can_apply_document_filter(data, kind) &&
                  document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
              "HSV query is A5 while raster execution is P4");
        data.active_plane()->common.opacity_mode = 4;
        check(can_apply_document_filter(data, kind), "HSV query permits current mode4");
        if (family == 0x10000400) {
            Document d(data);
            check(d.apply_hsv_filter({}).rejected() && !d.modified(),
                  "raster API refuses settings-only family without mutation");
        }
    }
    for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
        auto data = sample();
        data.layers[0].family = family;
        check(!can_apply_document_filter(data, kind), "HSV does not inherit the B3 query used by Dust");
    }
    for (int depth : {1, 2, 8, 16})
        for (bool present : {false, true}) {
            auto data = source(depth);
            if (present)
                data.active_plane()->raster->tiles[{0, 0}] =
                    std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
            const auto original = data.active_plane()->raster->tiles;
            Document d(data);
            const auto r = d.apply_hsv_filter({});
            check(r.status == FilterDriverStatus::WorkerFailed && !r.storage_changed && !r.changed_pixels &&
                      d.data.active_plane()->raster->tiles == original && d.modified() && !d.can_undo(),
                  "low-depth normal false precedes both entry locks and retains preBind dirty only");
        }
    for (int depth : {1, 2, 8, 16}) {
        auto data = source(depth);
        data.layers[0].common.resolution = 1e308;
        data.active_plane()->common.resolution = 1e-308;
        Document d(data);
        d.region_selection = rectangle_selection({0, 0, 1, 1});
        check(d.apply_hsv_filter({}).status == FilterDriverStatus::WorkerFailed &&
                  d.data.active_plane()->raster->tiles.empty(),
              "low-depth false precedes unconsumed inverse-DPI mapping");
    }
    for (int depth : {1, 2, 8, 16}) {
        Document d(source(depth, 8192, 8192));
        const auto r = d.apply_hsv_filter({});
        check(r.status == FilterDriverStatus::WorkerFailed && !r.storage_changed &&
                  d.data.active_plane()->raster->tiles.empty() && d.modified() && !d.can_undo(),
              "large sparse low-depth false consumes no full-page RGB scan budget");
    }
    for (int depth : {24, 32, 64})
        for (int mode : {0, 4, 5}) {
            auto data = sample(depth);
            data.active_plane()->common.opacity_mode = mode;
            Document d(data);
            const auto original = *d.data.active_plane()->raster;
            const auto r = d.apply_hsv_filter({});
            check(r.applied() && r.changed_pixels == 1 && d.can_undo() &&
                      d.data.active_plane()->raster->pixel(0, 0) == mapped(depth),
                  "literal BYTE/WORD conversion preserves alpha and runs in every mode including zero alpha");
            d.undo();
            check(d.data.active_plane()->raster->same_pixels(original) && d.modified(),
                  "typed HSV Undo restores source with native dirty retained");
            d.redo();
            check(d.data.active_plane()->raster->pixel(0, 0) == mapped(depth),
                  "typed HSV Redo restores complete mapped samples");
        }
    auto data = sample();
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    data.active_plane()->common.opacity_mode = 4;
    data.active_plane()->common.flags[2] = 0;
    data.active_plane()->common.runtime_operable = false;
    Document d(data);
    check(d.apply_hsv_filter({}).changed_pixels == 1 && d.data.active_plane()->raster->pixel(0, 0) == mapped(32) &&
              d.data.layers[0].planes[1].raster->pixel(0, 0).r == 108 * 257,
          "mode4 current branch executes visible unmarked busy current alone after sibling admits query");
    data.active_plane()->common.opacity_mode = 0;
    data.active_plane()->common.flags[2] = 1;
    d = Document(data);
    check(d.apply_hsv_filter({}).changed_pixels == 2,
          "marked traversal includes busy child after another child admits query");
    data.layers[0].common.flags[2] = 0;
    d = Document(data);
    check(d.apply_hsv_filter({}).status == FilterDriverStatus::Skipped && d.modified() && !d.can_undo(),
          "skipped owner retains all-child prebinding dirtiness");
}
void backing_and_normal_false() {
    for (int depth : {24, 32, 64}) {
        Document d(source(depth, 8192, 8192));
        d.region_selection = rectangle_selection({9000, 0, 1, 1});
        const auto r = d.apply_hsv_filter({});
        check(r.status == FilterDriverStatus::WorkerFailed && r.storage_changed &&
                  d.data.active_plane()->raster->tiles.size() == 1 && !d.can_undo() && !d.modified(),
              "large empty-ROI native false allocates00 without charging an unconsumed RGB scan");
    }
    for (int depth : {24, 32, 64}) {
        Document d(source(depth, 257, 257));
        auto bits = std::make_shared<BinaryMask>(257, 257);
        d.region_selection = {SelectionLayerState::Mask, {256, 256, 1, 1}, {}, bits, {257, 257}};
        const auto r = d.apply_hsv_filter({});
        check(r.applied() && r.storage_changed && r.changed_pixels == (depth == 24 ? 65536u : 0u) && d.can_undo() &&
                  d.data.active_plane()->raster->tiles.size() == 1 &&
                  d.data.active_plane()->raster->tiles.contains({0, 0}),
              "zero mask succeeds and retains only entry00; other missing tiles remain absent");
        const auto& raw = *d.data.active_plane()->raster->tiles.at({0, 0});
        check(raw.front() == 255 && raw.back() == (depth == 24 ? 255 : 0),
              "entry00 physical padding has native typed clear value");
    }
    for (int depth : {24, 32, 64}) {
        Document d(source(depth));
        d.region_selection = rectangle_selection({100, 100, 1, 1});
        const auto r = d.apply_hsv_filter({});
        check(r.status == FilterDriverStatus::WorkerFailed && r.storage_changed &&
                  r.changed_pixels == (depth == 24 ? 4u : 0u) && d.data.active_plane()->raster->tiles.size() == 1 &&
                  !d.can_undo() && !d.modified(),
              "empty ROI normal false retains source00 without preBind dirty or history");
        const auto pointer = d.data.active_plane()->raster->tiles.at({0, 0});
        const auto again = d.apply_hsv_filter({});
        check(again.status == FilterDriverStatus::WorkerFailed && !again.storage_changed &&
                  d.data.active_plane()->raster->tiles.at({0, 0}) == pointer,
              "repeated empty ROI false retains existing exact source pointer");
        d = Document(source(depth));
        d.region_selection = rectangle_selection({100, 100, 1, 1});
        auto preview = d.capture_filter_preview(kind);
        check(preview.run({HsvSettings{}}).status == FilterDriverStatus::WorkerFailed && preview.ready() &&
                  d.data.active_plane()->raster->tiles.empty(),
              "cached false entry allocation remains private");
        check(d.commit_filter_preview(preview).applied() && d.can_undo() &&
                  d.data.active_plane()->raster->tiles.size() == 1,
              "cached false accepts1219 even with empty bindings");
        d.undo();
        check(d.data.active_plane()->raster->tiles.size() == 1,
              "empty binding history retains source00 outside replay window");
    }
    auto data = source(32, 520, 260);
    put(*data.active_plane()->raster, 519, 259);
    const auto existing = data.active_plane()->raster->tiles.at({2, 1});
    Document d(data);
    d.region_selection = rectangle_selection({519, 259, 1, 1});
    check(d.apply_hsv_filter({}).applied() && d.data.active_plane()->raster->tiles.size() == 2 &&
              d.data.active_plane()->raster->tiles.contains({0, 0}) &&
              d.data.active_plane()->raster->pixel(519, 259) == mapped(32) &&
              existing->at((3 * 256 + 7) * 4 + 2) == 108,
          "whole-page clone/copyback preserves sparse map and transforms existing distant source");
    data = source(32, 1, 1);
    data.active_plane()->raster->set_pixel(0, 0, Pixel::rgba8(42, 42, 42, 0));
    const auto pointer = data.active_plane()->raster->tiles.at({0, 0});
    d = Document(data);
    const auto identity = d.apply_hsv_filter({});
    check(identity.applied() && !identity.changed_pixels && !identity.storage_changed && d.can_undo() &&
              d.data.active_plane()->raster->tiles.at({0, 0}) == pointer,
          "successful identity still records BOOL history while retaining COW backing");
}
void inverse_and_physical() {
    auto data = source(32, 8, 8);
    data.active_plane()->common.resolution = 200;
    data.active_plane()->raster->resolution = 75;
    for (int x : {3, 4, 5, 6, 7})
        put(*data.active_plane()->raster, x, 4);
    for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated})
        for (double dpi : {25., 400.}) {
            auto bits = std::make_shared<BinaryMask>(8, 8);
            bits->set(1, 2);
            Document d(data);
            d.region_selection = {state, {0, 2, 3, 1}, {2, 0}, bits, {8, 8}};
            d.region_selection.carrier_dpi = dpi;
            check(
                d.apply_hsv_filter({}).changed_pixels == 2 &&
                    d.data.active_plane()->raster->pixel(6, 4) == mapped(32) &&
                    d.data.active_plane()->raster->pixel(7, 4) == mapped(32) &&
                    d.data.active_plane()->raster->pixel(5, 4).r == 108 * 257,
                "HSV scans full source and samples inverse Common-DPI q-delta carrier bits independently of raster/carrier DPI");
        }
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        Document d(sample());
        d.region_selection = {state, {100, 100, 0, 0}, {100, 100}, {}, {2, 2}};
        check(d.apply_hsv_filter({}).changed_pixels == 1,
              "state0/1 ignore stored bounds and origin during HSV worker scan");
    }
    data = sample(24, 256, 256);
    Document tail(data);
    const auto original = encode_cel(tail.data);
    check(tail.apply_hsv_filter({}).rejected() && encode_cel(tail.data) == original && !tail.modified() &&
              !tail.can_undo(),
          "selected physical-tail access rejects before publishing source lock or earlier output");
    auto bits = std::make_shared<BinaryMask>(256, 256);
    bits->set(0, 0);
    tail.region_selection = {SelectionLayerState::Mask, {0, 0, 256, 256}, {}, bits, {256, 256}};
    check(tail.apply_hsv_filter({}).changed_pixels == 1 && tail.data.active_plane()->raster->pixel(0, 0) == mapped(24),
          "actual mask excludes unsafe physical tail before fourth-byte access");
    data = sample(24, 256, 2);
    put(*data.active_plane()->raster, 255, 0);
    auto expected = *data.active_plane()->raster->tiles.at({0, 0});
    expected[255 * 3 + 2] = 107;
    Document row(data);
    row.region_selection = rectangle_selection({255, 0, 1, 1});
    check(row.apply_hsv_filter({}).changed_pixels == 1 &&
              *row.data.active_plane()->raster->tiles.at({0, 0}) == expected,
          "fourth-byte identity copy preserves unselected next-row bytes and padding");
}
Document failure() {
    auto data = sample();
    data.layers[0].planes.push_back(source(8).layers[0].planes[0]);
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    return Document(data);
}
void history_and_refusal() {
    auto d = failure();
    d.transact("future", [](DocumentData& data) { data.layers[0].common.name = {9}; });
    d.undo();
    const auto r = d.apply_hsv_filter({});
    check(r.status == FilterDriverStatus::WorkerFailed && r.changed_pixels == 1 &&
              d.data.active_plane()->raster->pixel(0, 0) == mapped(32) &&
              d.data.layers[0].planes[1].raster->tiles.empty() &&
              d.data.layers[0].planes[2].raster->pixel(0, 0).r == 108 * 257 && d.can_redo() && !d.can_undo(),
          "later low-depth false retains earlier writes/Redo and skips remaining children without history");
    d = failure();
    auto preview = d.capture_filter_preview(kind);
    preview.run(HsvSettings{});
    auto alias = preview;
    check(d.commit_filter_preview(preview).applied() && d.can_undo() && !alias.ready() &&
              alias.run(HsvSettings{}).rejected(),
          "cached normal false accepts1219 and consumes all aliases");
    d.undo();
    check(d.data.active_plane()->raster->pixel(0, 0).r == 108 * 257, "cached typed history restores baseline");
    auto data = sample(32, 4, 4);
    auto second = sample(32, 8, 8).layers[0].planes[0];
    second.common.resolution = 200;
    second.raster->resolution = 75;
    put(*data.active_plane()->raster, 1, 1);
    put(*second.raster, 2, 2);
    data.layers[0].planes.push_back(second);
    for (bool cached : {false, true}) {
        d = Document(data);
        d.region_selection = rectangle_selection({1, 1, 1, 1});
        preview = d.capture_filter_preview(kind);
        check(preview.run(HsvSettings{}, cached).applied() && d.commit_filter_preview(preview).applied(),
              "mixed-DPI HSV accepts ordinary and cached history profiles");
        d.undo();
        check(d.data.active_plane()->raster->pixel(1, 1).r == 108 * 257 &&
                  d.data.layers[0].planes[1].raster->pixel(2, 2).r == (cached ? 108 : 107) * 257,
              "ordinary common child0 window and cached per-child window replay distinct native ranges");
    }
    const Document base(sample());
    const auto original = encode_cel(base.data);
    long allocations{};
    {
        d = base;
        hooks::count = 0;
        hooks::counting = true;
        d.apply_hsv_filter({});
        hooks::counting = false;
        allocations = hooks::count;
    }
    for (long i = 0; i < allocations; ++i) {
        d = base;
        hooks::fail = i;
        const auto result = d.apply_hsv_filter({});
        hooks::fail = -1;
        check(result.rejected() && encode_cel(d.data) == original && !d.modified() && !d.can_undo(),
              "allocation refusal through capture, computation and history preserves all live state");
    }
    d = base;
    HsvSettings settings{0, 0, -100};
    hooks::context = &settings;
    hooks::action = +[](void* p) { static_cast<HsvSettings*>(p)->brightness = 0; };
    check(d.apply_hsv_filter(settings).applied() && settings.brightness == 0 &&
              d.data.active_plane()->raster->pixel(0, 0).r == 0,
          "Document entry freezes settings before capture allocations");
    d = base;
    preview = d.capture_filter_preview(kind);
    preview.run(HsvSettings{});
    d.set_region_selection(d.region_selection);
    check(d.commit_filter_preview(preview).rejected() && encode_cel(d.data) == original && !d.can_undo(),
          "equal-value selection generation drift rejects stale HSV cache");
    d = base;
    preview = d.capture_filter_preview(kind);
    check(preview.run(ContrastSettings{}).rejected() && !preview.ready(),
          "HSV refuses another filter's settings variant");
    for (auto bad : {HsvSettings{181, 0, 0}, HsvSettings{0, -101, 0},
                     HsvSettings{0, 0, std::numeric_limits<double>::infinity()}}) {
        d = base;
        check(d.apply_hsv_filter(bad).rejected() && encode_cel(d.data) == original && !d.modified(),
              "invalid HSV settings reject atomically");
    }
    for (bool empty : {false, true}) {
        d = Document(source());
        if (empty)
            d.region_selection = rectangle_selection({100, 100, 1, 1});
        preview = d.capture_filter_preview(kind);
        std::stop_source stop;
        hooks::watched = d.data.active_plane()->raster->tile_bytes();
        hooks::cancel = &stop;
        hooks::fired = false;
        const auto result = preview.run(HsvSettings{}, false, stop.get_token());
        hooks::cancel = nullptr;
        check(hooks::fired && result.cancelled() && !preview.ready() && d.data.active_plane()->raster->tiles.empty() &&
                  !d.modified(),
              "cancellation during native entry allocation is private even before empty-ROI false");
    }
    d = base;
    std::stop_source stop;
    stop.request_stop();
    check(d.apply_hsv_filter({}, stop.get_token()).cancelled() && encode_cel(d.data) == original && !d.modified(),
          "pre-cancel preserves complete live document");
    d = base;
    d.data.layers[0].planes.push_back(source(32, 8192, 8192).layers[0].planes[0]);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    preview = d.capture_filter_preview(kind);
    const auto snapshot = encode_cel(d.data);
    check(preview.run(HsvSettings{}).applied() && preview.ready() && encode_cel(d.data) == snapshot && !d.modified() &&
              !d.can_undo(),
          "a one-pixel preview on large sparse siblings stays private until commit");
}
}  // namespace
int main() {
    try {
        admission_and_modes();
        backing_and_normal_false();
        inverse_and_physical();
        history_and_refusal();
        std::cout << checks << " HSV Document checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::cancel = nullptr;
        hooks::action = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
