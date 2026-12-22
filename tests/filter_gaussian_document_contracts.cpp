#include "retas/filters.hpp"
#include "../src/filters/filter_tool_kernels.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
#include <set>
namespace hooks {
long fail = -1, count{};
bool counting{};
void (*action)(void*){};
void* context{};
void visit() {
    if (counting)
        ++count;
    if (action) {
        const auto fn = action;
        action = nullptr;
        fn(context);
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
    hooks::visit();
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
constexpr auto kind = FilterKind::GaussianBlur;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
GaussianBlurSettings px(int radius = 0) {
    return {.size_mm = .5, .size_px = radius, .use_millimeters = false};
}
DocumentData source(int depth = 32, int width = 32, int height = 32, double dpi = 300) {
    auto d = make_document(width, height, depth, dpi);
    d.layers[0].common.flags[2] = 1;
    d.active_plane()->common.flags[2] = 1;
    d.active_plane()->pixels_changed = false;
    return d;
}
Plane child(int depth = 32, int width = 32, int height = 32, double dpi = 300) {
    return source(depth, width, height, dpi).layers[0].planes[0];
}
void point(Raster& r, int x, int y) {
    r.set_pixel(x, y, Pixel::rgba8(254, 127, 30, 254));
}
bool snapped(const Raster& r, int x, int y) {
    return r.pixel(x, y).r == 65535 && r.pixel(x, y).a == 65535;
}
std::set<TileCoord> keys(const Raster& r) {
    std::set<TileCoord> out;
    for (const auto& [key, bytes] : r.tiles)
        out.insert(key);
    return out;
}
void query_driver() {
    for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(can_apply_document_filter(data, kind), "Gaussian query admits all five primary families");
        check(document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
              "Gaussian raster execution separates settings-only family");
        if (family == 0x10000400) {
            Document d(data);
            check(d.apply_gaussian_filter(px()).rejected() && !d.modified() && !d.can_undo(),
                  "settings-only owner cannot capture a raster operation");
        }
    }
    for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(!can_apply_document_filter(data, kind), "Gaussian query excludes Dust-only secondary families");
    }
    auto data = source();
    point(*data.active_plane()->raster, 3, 3);
    auto other = child();
    point(*other.raster, 3, 3);
    data.layers[0].planes.push_back(other);
    data.active_plane()->common.flags[2] = 0;
    data.active_plane()->common.opacity_mode = 4;
    data.active_plane()->common.runtime_operable = false;
    data.active_plane()->common.flags[0] = 1;
    Document d(data);
    check(d.apply_gaussian_filter(px()).applied(),
          "another marked operable child admits current unmarked mode4 execution");
    check(d.data.active_plane()->raster->pixel(3, 3).r == 254 * 257 &&
              d.data.active_plane()->raster->pixel(3, 3).a == 65535 &&
              !snapped(*d.data.layers[0].planes[1].raster, 3, 3),
          "mode4 changes active alpha only and bypasses marked siblings");
    data.active_plane()->common.opacity_mode = 0;
    data.active_plane()->common.flags[2] = 1;
    d = Document(data);
    check(d.apply_gaussian_filter(px()).changed_pixels == 2,
          "ordinary marked driver includes busy and nonoperable children after query admission");
    data.layers[0].common.flags[2] = 0;
    d = Document(data);
    check(d.apply_gaussian_filter(px()).status == FilterDriverStatus::Skipped && d.modified() && !d.can_undo(),
          "skipped owner retains prebinding dirtiness without history");
    data.layers[0].common.flags[1] = 0;
    check(!can_apply_document_filter(data, kind), "hidden owner disables Gaussian query");
}
void geometry_and_mask() {
    auto data = source(32, 64, 64);
    data.layers[0].common.x = 10;
    data.layers[0].common.y = 20;
    data.active_plane()->common.resolution = 600;
    data.active_plane()->common.x = 999;
    data.active_plane()->common.y = -999;
    for (auto p : {std::array{25, 26}, std::array{44, 45}, std::array{24, 26}, std::array{45, 46}})
        point(*data.active_plane()->raster, p[0], p[1]);
    Document d(data);
    d.region_selection = rectangle_selection({5, 6, 20, 20}, {30, 40}, {100, 80});
    check(d.apply_gaussian_filter(px()).changed_pixels == 2 && snapped(*d.data.active_plane()->raster, 25, 26) &&
              snapped(*d.data.active_plane()->raster, 44, 45) && !snapped(*d.data.active_plane()->raster, 24, 26) &&
              !snapped(*d.data.active_plane()->raster, 45, 46),
          "literal selected ROI is[25,26,45,46), with unscaled bbox and ignored child origin");
    for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated})
        for (double dpi : {150., 600.}) {
            auto bits = std::make_shared<BinaryMask>(100, 80);
            bits->set(5, 6);
            d = Document(data);
            d.region_selection = {state, {5, 6, 20, 20}, {30, 40}, bits, {100, 80}};
            d.region_selection.carrier_dpi = dpi;
            check(d.apply_gaussian_filter(px()).changed_pixels == 1 &&
                      snapped(*d.data.active_plane()->raster, 25, 26) &&
                      !snapped(*d.data.active_plane()->raster, 44, 45),
                  "Gaussian mask samples carrier(5,6) at target(25,26), independently of carrier DPI");
        }
    data = source(32, 20, 20);
    data.layers[0].common.x = 1;
    data.layers[0].common.y = 1;
    data.active_plane()->common.resolution = 450;
    point(*data.active_plane()->raster, 12, 12);
    point(*data.active_plane()->raster, 13, 13);
    d = Document(data);
    d.region_selection = cleared_selection({900, 900}, {10, 10});
    check(d.apply_gaussian_filter(px()).changed_pixels == 1 && snapped(*d.data.active_plane()->raster, 12, 12) &&
              !snapped(*d.data.active_plane()->raster, 13, 13),
          "state0 page edges truncate negative fractions toward zero and ignore selection origin");
    for (double common : {150., 600.}) {
        data = source(32, 17, 17);
        data.active_plane()->common.resolution = common;
        point(*data.active_plane()->raster, 8, 8);
        auto expected = *data.active_plane()->raster;
        detail::gaussian_region(expected, 0, 3, {0, 0, 17, 17}, nullptr, {});
        d = Document(data);
        d.region_selection = cleared_selection({}, {100, 100});
        check(d.apply_gaussian_filter(px(3)).applied() && d.data.active_plane()->raster->same_pixels(expected),
              "PX radius remains3 for independent plane/owner DPI");
        data.active_plane()->raster->resolution = 150;
        auto metric = px();
        metric.use_millimeters = true;
        metric.size_mm = 1.27;
        expected = *data.active_plane()->raster;
        detail::gaussian_region(expected, 0, 7.5, {0, 0, 17, 17}, nullptr, {});
        d = Document(data);
        d.region_selection = cleared_selection({}, {100, 100});
        check(d.apply_gaussian_filter(metric).applied() && d.data.active_plane()->raster->same_pixels(expected),
              "MM radius uses actual raster DPI150 while geometry uses plane Common DPI");
    }
}
void storage_and_history() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Document d(source(depth, 3, 3));
        const auto r = d.apply_gaussian_filter(px());
        check(r.applied() && r.storage_changed && d.can_undo() && d.modified() &&
                  d.data.active_plane()->raster->tiles.size() == 1,
              "seven-depth normal success records typed history including final-copy backing");
        check(r.changed_pixels == (depth == 24 ? 9u : 0u),
              "native backing allocation has separate logical pixel count");
        d.undo();
        check(d.data.active_plane()->raster->tiles.empty() && d.modified(),
              "Undo restores absent backing while retaining native dirty latch");
        d.redo();
        check(d.data.active_plane()->raster->tiles.size() == 1, "Redo restores final-copy topology");
    }
    for (int depth : {32, 64}) {
        auto data = source(depth, 769, 769);
        Document d(data);
        d.region_selection = {
            SelectionLayerState::Mask, {768, 300, 1, 1}, {}, std::make_shared<const BinaryMask>(769, 769), {769, 769}};
        const auto r = d.apply_gaussian_filter(px());
        const std::set<TileCoord> expected = depth == 32 ? std::set<TileCoord>{{2, 0}, {3, 0}, {2, 1}, {3, 1}, {3, 2}}
                                                         : std::set<TileCoord>{{2, 0}, {3, 0}, {2, 1}, {3, 1}};
        check(r.applied() && r.storage_changed && r.changed_pixels == 0 &&
                  keys(*d.data.active_plane()->raster) == expected,
              "zero-mask RGBA copy includes margin and32-bit terminal NextY, using independent literal sets");
        for (const auto& [key, bytes] : d.data.active_plane()->raster->tiles)
            check(selection_detail::raw_pixel(*d.data.active_plane()->raster, key.x * 256, key.y * 256) ==
                      selection_detail::clear_word(depth),
                  "new RGBA backing is transparent white typed clear");
        auto& image = *d.data.active_plane()->raster;
        image.tiles.at({3, 0})->back() = 19;
        const auto padding = image.tiles.at({3, 0})->back();
        check(d.apply_gaussian_filter(px()).changed_pixels == 0 && image.tiles.at({3, 0})->back() == padding,
              "repeated final Copy retains raw padding outside logical edge");
        d = Document(source(depth, 512, 512));
        d.data.layers[0].common.x = -2560;
        d.data.layers[0].common.y = -2560;
        d.data.active_plane()->common.resolution = 30;
        d.region_selection = cleared_selection({}, {1, 1});
        check(d.apply_gaussian_filter(px()).applied() &&
                  keys(*d.data.active_plane()->raster) == std::set<TileCoord>{{0, 0}},
              "state0 collapsed ROI retains origin256 and copies its left/top margin");
    }
    for (int depth : {32, 64}) {
        auto data = source(depth, 512, 512);
        data.layers[0].common.x = -512;
        data.layers[0].common.y = -512;
        Document d(data);
        d.region_selection = cleared_selection({}, {1, 1});
        check(d.apply_gaussian_filter(px()).applied() &&
                  keys(*d.data.active_plane()->raster) == std::set<TileCoord>{{1, 1}},
              "work entirely outside target still copies the part of its margin intersecting the page");
    }
}
Document failure() {
    auto data = source(32, 64, 64, 100);
    point(*data.active_plane()->raster, 15, 15);
    auto second = child(32, 64, 64, 10);
    data.layers[0].planes.push_back(second);
    auto third = child(32, 64, 64, 100);
    point(*third.raster, 15, 15);
    data.layers[0].planes.push_back(third);
    Document d(data);
    d.region_selection = rectangle_selection({10, 10, 10, 10}, {}, {64, 64});
    return d;
}
void preparation_and_failure() {
    auto d = failure();
    d.transact("future", [](DocumentData& data) { data.layers[0].common.name = {9}; });
    d.undo();
    const auto r = d.apply_gaussian_filter(px());
    check(r.status == FilterDriverStatus::WorkerFailed && r.changed_pixels == 1 && !d.can_undo() && d.can_redo() &&
              snapped(*d.data.layers[0].planes[0].raster, 15, 15) &&
              !snapped(*d.data.layers[0].planes[2].raster, 15, 15),
          "later empty page intersection stops driver and retains earlier writes plus Redo without new history");
    for (const auto& p : d.data.layers[0].planes)
        check(p.raster_modified, "ordinary prebind includes failed and unexecuted siblings");
    d = failure();
    auto preview = d.capture_filter_preview(kind);
    const auto before = encode_cel(d.data);
    auto alias = preview;
    check(preview.run(px()).status == FilterDriverStatus::WorkerFailed && preview.ready() &&
              encode_cel(d.data) == before && !d.modified(),
          "normal false still prepares a private ready cache");
    check(d.commit_filter_preview(preview).applied() && d.can_undo() && !alias.ready() && alias.run(px()).rejected(),
          "cached acceptance records1219 and consumes every token alias");
    d.undo();
    check(!snapped(*d.data.active_plane()->raster, 15, 15), "cached typed history restores pre-preview baseline");
    d = failure();
    preview = d.capture_filter_preview(kind);
    check(preview.run(px(), false).status == FilterDriverStatus::WorkerFailed &&
              d.commit_filter_preview(preview).status == FilterDriverStatus::WorkerFailed && !d.can_undo(),
          "preview-disabled preparation retains ordinary false/history policy");
    d = Document(source());
    point(*d.data.active_plane()->raster, 3, 3);
    preview = d.capture_filter_preview(kind);
    preview.run(px());
    check(preview.run(DustSettings{}).rejected() && !preview.ready() && d.commit_filter_preview(preview).rejected(),
          "mismatched packet invalidates previously prepared output");
    preview = d.capture_filter_preview(kind);
    preview.run(px());
    d.set_region_selection(d.region_selection);
    check(d.commit_filter_preview(preview).rejected() && !d.can_undo(),
          "equal selection generation drift rejects prepared publication");
    preview = d.capture_filter_preview(kind);
    preview.run(px());
    (*d.data.active_plane()->raster->tiles.at({0, 0}))[0] = 17;
    check(d.commit_filter_preview(preview).rejected() && !d.can_undo(),
          "deep witness rejects untracked raw backing drift");
    for (bool cached : {false, true}) {
        auto data = source(32, 64, 64, 100);
        data.layers[0].planes[0] = child(32, 64, 64, 200);
        data.layers[0].planes[0].common.flags[2] = 0;
        auto other = child(32, 64, 64, 50);
        point(*other.raster, 15, 15);
        data.layers[0].planes.push_back(other);
        d = Document(data);
        d.region_selection = rectangle_selection({10, 10, 10, 10}, {}, {64, 64});
        preview = d.capture_filter_preview(kind);
        preview.run(px(), cached);
        check(d.commit_filter_preview(preview).applied() && snapped(*d.data.layers[0].planes[1].raster, 15, 15),
              "mixed-DPI Gaussian worker keeps bbox10..20 unscaled under either preparation mode");
        auto& image = *d.data.layers[0].planes[1].raster;
        image.set_pixel(6, 6, Pixel::rgba8(33, 33, 33));
        image.set_pixel(25, 25, Pixel::rgba8(44, 44, 44));
        d.undo();
        const auto& replayed = *d.data.layers[0].planes[1].raster;
        check(
            snapped(replayed, 15, 15) && replayed.pixel(6, 6).r == (cached ? 65535 : 33 * 257) &&
                replayed.pixel(25, 25).r == (cached ? 44 * 257 : 65535),
            "cached history replays child window5..10 while ordinary history replays child0 window20..40, independently of worker10..20");
    }
}
void refusal_and_snapshot() {
    Document base(source(32, 7, 7));
    point(*base.data.active_plane()->raster, 3, 3);
    const auto before = encode_cel(base.data);
    long allocations{};
    {
        auto d = base;
        hooks::count = 0;
        hooks::counting = true;
        const auto r = d.apply_gaussian_filter(px());
        hooks::counting = false;
        allocations = hooks::count;
        check(r.applied(), "allocation witness exercises successful Document operation");
    }
    for (long i = 0; i < allocations; ++i) {
        auto d = base;
        hooks::fail = i;
        const auto r = d.apply_gaussian_filter(px());
        hooks::fail = -1;
        check(r.rejected() && encode_cel(d.data) == before && !d.modified() && !d.can_undo(),
              "allocation failure anywhere in capture worker or history leaves live document unchanged");
    }
    auto d = base;
    auto request = px(3);
    auto expected = base;
    expected.apply_gaussian_filter(request);
    hooks::context = &request;
    hooks::action = +[](void* p) { static_cast<GaussianBlurSettings*>(p)->size_px = 0; };
    const auto r = d.apply_gaussian_filter(request);
    hooks::action = nullptr;
    check(r.applied() && request.size_px == 0 &&
              d.data.active_plane()->raster->same_pixels(*expected.data.active_plane()->raster),
          "public entry freezes settings before its first allocating capture");
    std::stop_source stop;
    stop.request_stop();
    d = base;
    check(d.apply_gaussian_filter(px(), stop.get_token()).cancelled() && encode_cel(d.data) == before && !d.can_undo(),
          "pre-cancel leaves source and history unchanged");
    auto preview = d.capture_filter_preview(kind);
    preview.run(px());
    check(preview.run(px(), true, stop.get_token()).cancelled() && !preview.ready(),
          "cancelled rerun invalidates an earlier ready cache");
    d = base;
    d.data.layers[0].planes.push_back(child(32, 8192, 8192));
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    preview = d.capture_filter_preview(kind);
    const auto snapshot = encode_cel(d.data);
    check(preview.run(px()).applied() && preview.ready() && encode_cel(d.data) == snapshot && !d.modified() &&
              !d.can_undo(),
          "a one-pixel preview on large sparse siblings stays private until commit");
}
}  // namespace
int main() {
    try {
        query_driver();
        geometry_and_mask();
        storage_and_history();
        preparation_and_failure();
        refusal_and_snapshot();
        std::cout << checks << " Gaussian Document checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::action = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
