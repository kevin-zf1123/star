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
void visit(std::size_t n) {
    if (counting)
        ++count;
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
constexpr std::array kinds{FilterKind::ColorBalance, FilterKind::UnsharpMask};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
FilterSettings settings(FilterKind kind) {
    return kind == FilterKind::ColorBalance ? FilterSettings{ColorBalanceSettings{}}
                                            : FilterSettings{UnsharpMaskSettings{1, 0, 100}};
}
FilterDriverResult run(Document& d, FilterKind kind) {
    return kind == FilterKind::ColorBalance ? d.apply_color_balance_filter({}) : d.apply_unsharp_filter({1, 0, 100});
}
DocumentData source(int depth = 32, int width = 3, int height = 3) {
    auto data = make_document(width, height, depth, 100);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
void color(Raster& r, int x, int y) {
    if (r.depth >= 32)
        r.set_pixel(x, y, r.depth == 64 ? Pixel{33, 37, 41, 1} : Pixel::rgba8(33, 37, 41, 0));
    else {
        auto& bytes = r.tiles[{x / 256, y / 256}];
        if (!bytes)
            bytes = std::make_shared<Bytes>(r.tile_bytes(), 0xa5);
        const auto at = (std::size_t(y % 256) * 256 + x % 256) * 3;
        bytes->at(at) = 41;
        bytes->at(at + 1) = 37;
        bytes->at(at + 2) = 33;
    }
}
void admission_and_backing() {
    for (auto kind : kinds) {
        for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
            auto data = source();
            data.layers[0].family = family;
            data.active_plane()->common.opacity_mode = 4;
            check(can_apply_document_filter(data, kind) &&
                      document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
                  "color drivers admit A5 query including mode4 and execute P4 only");
        }
        for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
            auto data = source();
            data.layers[0].family = family;
            check(!can_apply_document_filter(data, kind), "color query excludes B3");
        }
        for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
            Document d(source(depth));
            auto bits = std::make_shared<BinaryMask>(3, 3);
            d.region_selection = {SelectionLayerState::Mask, {0, 0, 3, 3}, {}, bits, {3, 3}};
            const auto r = run(d, kind);
            const bool low_fail = kind == FilterKind::ColorBalance && depth < 24;
            check(r.status == (low_fail ? FilterDriverStatus::WorkerFailed : FilterDriverStatus::Applied) &&
                      d.data.active_plane()->raster->tiles.size() == (low_fail ? 0u : 1u) && d.can_undo() == !low_fail,
                  "seven-depth zero-mask output preserves each native BOOL and entry-lock rule");
            if (!low_fail) {
                const auto& bytes = *d.data.active_plane()->raster->tiles.at({0, 0});
                check(bytes.front() == (depth >= 24 ? 255 : 0) && bytes.back() == (depth == 24 ? 255 : 0),
                      "typed entry backing preserves full physical padding");
            }
        }
        for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
            Document d(source(depth, 8192, 8192));
            d.region_selection = rectangle_selection({9000, 0, 1, 1});
            const auto r = run(d, kind);
            const bool low_fail = kind == FilterKind::ColorBalance && depth < 24;
            check(r.status == FilterDriverStatus::WorkerFailed && r.storage_changed == !low_fail &&
                      d.data.active_plane()->raster->tiles.size() == (low_fail ? 0u : 1u) && !d.can_undo() &&
                      !d.modified(),
                  "large empty ROI false performs only the depth-appropriate entry lock without full-page scan");
        }
        auto data = source(8);
        data.layers[0].common.resolution = 1e308;
        data.active_plane()->common.resolution = 1e-308;
        Document d(data);
        d.region_selection = rectangle_selection({0, 0, 1, 1});
        check(run(d, kind).status ==
                  (kind == FilterKind::ColorBalance ? FilterDriverStatus::WorkerFailed : FilterDriverStatus::Applied),
              "low-depth identity/failure does not consume inverse point geometry");
    }
}
void literals_and_selection() {
    for (int depth : {24, 32, 64})
        for (int mode : {0, 4, 5}) {
            auto data = source(depth);
            data.active_plane()->common.opacity_mode = mode;
            color(*data.active_plane()->raster, 0, 0);
            const auto before = *data.active_plane()->raster;
            Document d(data);
            check(d.apply_color_balance_filter({}).changed_pixels == 1 &&
                      d.data.active_plane()->raster->pixel(0, 0) ==
                          (depth == 64 ? Pixel{32, 36, 40, 1} : Pixel::rgba8(32, 36, 40, depth == 24 ? 255 : 0)),
                  "neutral ColorBalance literal retains reciprocal truncation, alpha and mode-independent RGB");
            d.undo();
            check(d.data.active_plane()->raster->same_pixels(before), "ColorBalance typed Undo restores exact source");
        }
    for (auto kind : kinds) {
        auto data = source(64, 8, 8);
        data.active_plane()->common.resolution = 200;
        data.active_plane()->raster->resolution = 75;
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                data.active_plane()->raster->set_pixel(
                    x, y, kind == FilterKind::ColorBalance ? Pixel{33, 37, 41, 0} : Pixel{1000, 1000, 1000, 0});
        for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated})
            for (double dpi : {25., 400.}) {
                auto bits = std::make_shared<BinaryMask>(8, 8);
                bits->set(1, 2);
                Document d(data);
                d.region_selection = {state, {0, 2, 3, 1}, {2, 0}, bits, {8, 8}};
                d.region_selection.carrier_dpi = dpi;
                const auto r = run(d, kind);
                check(r.changed_pixels == 4 &&
                          d.data.active_plane()->raster->pixel(6, 4) ==
                              (kind == FilterKind::ColorBalance ? Pixel{32, 36, 40, 0} : Pixel{1889, 1889, 1889, 0}) &&
                          d.data.active_plane()->raster->pixel(7, 4).r ==
                              (kind == FilterKind::ColorBalance ? 32 : 1834) &&
                          d.data.active_plane()->raster->pixel(5, 4).r ==
                              (kind == FilterKind::ColorBalance ? 33 : 1000),
                      "inverse Common-DPI original-mask selection and full-WORD arithmetic use full-page center scan");
            }
        Document d(data);
        d.data.active_plane()->common.opacity_mode = 4;
        d.data.layers[0].planes.push_back(d.data.layers[0].planes[0]);
        d.data.active_plane()->common.flags[2] = 0;
        d.data.active_plane()->common.runtime_operable = false;
        check(run(d, kind).applied() &&
                  d.data.layers[0].planes[1].raster->pixel(0, 0) == data.active_plane()->raster->pixel(0, 0),
              "visible current mode4 executes alone despite busy/unmarked current after sibling admits query");
    }
    auto data = source(32, 3, 1);
    for (int x = 0; x < 3; ++x)
        data.active_plane()->raster->set_pixel(
            x, 0, Pixel::rgba8(x == 1 ? 99 : 104, x == 1 ? 99 : 104, x == 1 ? 99 : 104, 0));
    Document d(data);
    d.region_selection = rectangle_selection({1, 0, 1, 1});
    check(d.apply_unsharp_filter({1, 3, 50}).changed_pixels == 1 &&
              d.data.active_plane()->raster->pixel(1, 0) == Pixel::rgba8(100, 100, 100, 0),
          "BYTE Unsharp selected center retains unselected full-source neighborhood and signed truncation");
    data = source(24, 256, 256);
    Document low(data);
    check(low.apply_unsharp_filter({1, 0, 100}).applied() && low.data.active_plane()->raster->tiles.size() == 1,
          "Unsharp RGB24 identity has no fourth-byte tail access");
    color(*data.active_plane()->raster, 0, 0);
    Document tail(data);
    const auto original = encode_cel(data);
    check(tail.apply_color_balance_filter({}).rejected() && encode_cel(tail.data) == original && !tail.modified(),
          "ColorBalance physical tail refuses complete private candidate");
}
void history_and_refusal() {
    for (auto kind : kinds) {
        auto data = source(64, 4, 4);
        for (int y = 0; y < 4; ++y)
            for (int x = 0; x < 4; ++x)
                data.active_plane()->raster->set_pixel(
                    x, y, kind == FilterKind::ColorBalance ? Pixel{33, 37, 41, 0} : Pixel{1000, 1000, 1000, 0});
        auto small = source(64, 1, 1).layers[0].planes[0];
        data.layers[0].planes.push_back(small);
        data.layers[0].planes.push_back(data.layers[0].planes[0]);
        Document d(data);
        d.region_selection = rectangle_selection({2, 2, 1, 1});
        d.transact("future", [](DocumentData& value) { value.layers[0].common.name = {9}; });
        d.undo();
        const auto r = run(d, kind);
        check(
            r.status == FilterDriverStatus::WorkerFailed && r.changed_pixels == 1 &&
                d.data.layers[0].planes[1].raster->tiles.size() == 1 &&
                d.data.layers[0].planes[2].raster->pixel(2, 2) == data.layers[0].planes[2].raster->pixel(2, 2) &&
                d.can_redo() && !d.can_undo(),
            "later empty ROI false retains earlier RGB, current source00, Redo and skips later sibling without history");
        d = Document(data);
        d.region_selection = rectangle_selection({2, 2, 1, 1});
        auto preview = d.capture_filter_preview(kind);
        check(preview.run(settings(kind)).status == FilterDriverStatus::WorkerFailed && preview.ready() &&
                  d.data.layers[0].planes[1].raster->tiles.empty(),
              "cached normal false remains private and ready");
        auto alias = preview;
        check(d.commit_filter_preview(preview).applied() && d.can_undo() && !alias.ready(),
              "cached false forces1219 and consumes aliases");
        d.undo();
        check(d.data.active_plane()->raster->pixel(2, 2) == data.active_plane()->raster->pixel(2, 2) &&
                  d.data.layers[0].planes[1].raster->tiles.size() == 1,
              "cached per-child history restores bound RGB and retains unbound false source00");
        data = source();
        color(*data.active_plane()->raster, 0, 0);
        const Document base(data);
        const auto original = encode_cel(data);
        long allocations{};
        {
            d = base;
            hooks::count = 0;
            hooks::counting = true;
            run(d, kind);
            hooks::counting = false;
            allocations = hooks::count;
        }
        for (long i = 0; i < allocations; ++i) {
            d = base;
            hooks::fail = i;
            const auto result = run(d, kind);
            hooks::fail = -1;
            check(result.rejected() && encode_cel(d.data) == original && !d.modified() && !d.can_undo(),
                  "all capture, candidate and history allocations fail atomically");
        }
        d = base;
        preview = d.capture_filter_preview(kind);
        preview.run(settings(kind));
        d.set_region_selection(d.region_selection);
        check(d.commit_filter_preview(preview).rejected() && encode_cel(d.data) == original && !d.can_undo(),
              "stale generation rejects ready candidate");
        d = Document(source());
        d.region_selection = rectangle_selection({100, 100, 1, 1});
        preview = d.capture_filter_preview(kind);
        std::stop_source stop;
        hooks::watched = d.data.active_plane()->raster->tile_bytes();
        hooks::cancel = &stop;
        hooks::fired = false;
        const auto cancelled = preview.run(settings(kind), false, stop.get_token());
        hooks::cancel = nullptr;
        check(hooks::fired && cancelled.cancelled() && !preview.ready() &&
                  d.data.active_plane()->raster->tiles.empty() && !d.modified(),
              "cancellation during source entry preparation precedes normal false and stays atomic");
        d = base;
        d.data.layers[0].planes.push_back(source(32, 8192, 8192).layers[0].planes[0]);
        d.region_selection = rectangle_selection({0, 0, 1, 1});
        preview = d.capture_filter_preview(kind);
        const auto snapshot = encode_cel(d.data);
        check(preview.run(settings(kind)).applied() && preview.ready() && encode_cel(d.data) == snapshot &&
                  !d.modified() && !d.can_undo(),
              "a one-pixel preview on large sparse siblings stays private until commit");
    }
}
}  // namespace
int main() {
    try {
        admission_and_backing();
        literals_and_selection();
        history_and_refusal();
        std::cout << checks << " color Document checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::cancel = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
