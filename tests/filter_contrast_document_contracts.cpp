#include "retas/filters.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <new>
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
constexpr auto kind = FilterKind::Contrast;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
ContrastSettings dark() {
    return {.contrast = 0, .brightness = -20};
}
DocumentData source(int depth = 32, int width = 7, int height = 7, double dpi = 100) {
    auto data = make_document(width, height, depth, dpi);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
Plane child(int depth = 32, int width = 7, int height = 7, double dpi = 100) {
    return source(depth, width, height, dpi).layers[0].planes[0];
}
void gray(Raster& image, int x, int y, int value = 100) {
    image.set_pixel(x, y, Pixel::rgba8(value, value, value, 255));
}
void admission_and_status() {
    for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(can_apply_document_filter(data, kind) &&
                  document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
              "Contrast separates five-family query and four-family raster execution");
        if (family == 0x10000400) {
            Document d(data);
            check(d.apply_contrast_filter(dark()).rejected() && !d.can_undo() && !d.modified(),
                  "raster API rejects settings-only owner without mutation");
        }
    }
    for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(!can_apply_document_filter(data, kind), "secondary Dust families do not admit Contrast");
    }
    for (int depth : {1, 2, 8, 16}) {
        Document d(source(depth));
        const auto before = encode_cel(d.data);
        const auto r = d.apply_contrast_filter(dark());
        check(r.status == FilterDriverStatus::WorkerFailed && encode_cel(d.data) == before && !d.can_undo() &&
                  d.modified() && d.data.active_plane()->raster->tiles.empty(),
              "low-depth normal false retains prebinding dirty and exact missing backing without history");
    }
    for (int depth : {24, 32, 64}) {
        Document d(source(depth, 1, 1));
        const auto r = d.apply_contrast_filter(depth == 24 ? dark() : ContrastSettings{});
        check(r.applied() && r.storage_changed && d.can_undo() && d.data.active_plane()->raster->tiles.size() == 1,
              "successful source-empty worker keeps entry write-lock00 and native history");
        check(r.changed_pixels == (depth == 24 ? 1u : 0u), "entry clear has independent pixel and backing counts");
        if (depth == 24)
            check(d.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(235, 235, 235),
                  "RGB24 entry00 is scanned as present white before darkening");
        d.undo();
        check(d.data.active_plane()->raster->tiles.empty() && d.modified(),
              "typed Undo restores absent00 and retains native dirty state");
        d.redo();
        check(d.data.active_plane()->raster->tiles.size() == 1, "typed Redo restores entry00");
    }
    auto data = source();
    gray(*data.active_plane()->raster, 3, 3);
    auto other = child();
    gray(*other.raster, 3, 3);
    data.layers[0].planes.push_back(other);
    data.active_plane()->common.flags[2] = 0;
    data.active_plane()->common.runtime_operable = false;
    data.active_plane()->common.opacity_mode = 4;
    Document d(data);
    check(d.apply_contrast_filter(dark()).applied() && d.data.active_plane()->raster->pixel(3, 3).a == 235 * 257 &&
              d.data.layers[0].planes[1].raster->pixel(3, 3).a == 65535,
          "mode4 executes visible unmarked current alone after another child admits query");
    data.active_plane()->common.opacity_mode = 0;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->common.flags[0] = 1;
    d = Document(data);
    check(d.apply_contrast_filter(dark()).changed_pixels == 2,
          "marked driver includes busy nonoperable child after query admission");
    data.layers[0].common.flags[2] = 0;
    d = Document(data);
    check(d.apply_contrast_filter(dark()).status == FilterDriverStatus::Skipped && d.modified() && !d.can_undo(),
          "skipped owner still publishes all-child prebinding dirtiness");
}
void word_and_physical_bytes() {
    auto data = source(64, 1, 1);
    data.active_plane()->raster->set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 1});
    Document d(data);
    check(d.apply_contrast_filter({}).changed_pixels == 1 &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0x1200, 0x5600, 0x9a00, 1},
          "64-bit ordinary Contrast maps high BYTE and clears low bytes even for identity parameters and alpha1");
    data.active_plane()->common.opacity_mode = 4;
    data.active_plane()->raster->set_pixel(0, 0, {0x1234, 0x5678, 0x9abc, 0x1201});
    d = Document(data);
    check(d.apply_contrast_filter({}).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0x1234, 0x5678, 0x9abc, 0x1200},
          "64-bit mode4 quantizes only alpha through its high BYTE");
    data.active_plane()->common.opacity_mode = 5;
    data.active_plane()->raster->set_pixel(0, 0, {65535, 65535, 65535, 1});
    d = Document(data);
    check(d.apply_contrast_filter({}).applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel{0xff00, 0xff00, 0xff00, 1},
          "mode5 does not add a white-key exclusion to ordinary Contrast");
    data = source(24, 2, 1);
    auto bytes = std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 255);
    std::copy_n(Bytes{10, 20, 30, 40, 50, 60, 70}.begin(), 7, bytes->begin());
    data.active_plane()->raster->tiles[{0, 0}] = bytes;
    data.active_plane()->common.opacity_mode = 4;
    d = Document(data);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    const auto r = d.apply_contrast_filter(dark());
    const auto& out = *d.data.active_plane()->raster->tiles.at({0, 0});
    check(r.applied() && r.changed_pixels == 1 &&
              Bytes(out.begin(), out.begin() + 7) == Bytes{10, 20, 30, 20, 50, 60, 70},
          "RGB24 selected mode4 changes next physical B outside selected sample");
    d.undo();
    check(Bytes(d.data.active_plane()->raster->tiles.at({0, 0})->begin(),
                d.data.active_plane()->raster->tiles.at({0, 0})->begin() + 7) == Bytes{10, 20, 30, 20, 50, 60, 70},
          "typed ROI replay leaves neighbor outside its one-pixel window unchanged");
    data = source(24, 512, 256);
    data.active_plane()->common.opacity_mode = 4;
    d = Document(data);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    check(d.apply_contrast_filter({}).applied() && d.data.active_plane()->raster->tiles.size() == 2,
          "selected mode4 materializes all blocks before individual selection tests");
    for (int depth : {24, 32, 64}) {
        data = source(depth, 257, 1);
        data.active_plane()->common.opacity_mode = 4;
        d = Document(data);
        check(d.apply_contrast_filter({.contrast = 0, .brightness = 20}).applied() &&
                  d.data.active_plane()->raster->tiles.size() == 2,
              "whole mode4 positive zero entry fills all other missing blocks");
        check(d.data.active_plane()->raster->pixel(256, 0) ==
                  (depth == 24 ? Pixel::rgba8(255, 255, 255)
                               : Pixel{65535, 65535, 65535, std::uint16_t(depth == 32 ? 20 * 257 : 20 * 256)}),
              "whole missing RectFill uses white RGB and BYTE alpha lifted by depth, with RGB24 white-only");
    }
    data = source();
    data.active_plane()->raster->tiles[{0, 0}] = std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0);
    const auto raw = data.active_plane()->raster->tiles.at({0, 0});
    d = Document(data);
    const auto identity = d.apply_contrast_filter({});
    check(
        identity.applied() && !identity.storage_changed && !identity.changed_pixels && d.can_undo() &&
            d.data.active_plane()->raster->tiles.at({0, 0}) == raw,
        "normal identity succeeds without pruning present transparent-black backing or replacing its live COW pointer");
}
void inverse_selection() {
    auto data = source(32, 32, 32);
    data.active_plane()->common.resolution = 200;
    for (int x : {3, 4, 5, 6, 7, 8})
        gray(*data.active_plane()->raster, x, 4);
    Document d(data);
    d.region_selection = rectangle_selection({2, 2, 2, 2});
    check(d.apply_contrast_filter(dark()).changed_pixels == 4,
          "inverse-DPI pixel gate admits x4..7 from raw bbox2..4, not the bbox's direct target rectangle");
    check(d.data.active_plane()->raster->pixel(3, 4).r == 100 * 257 &&
              d.data.active_plane()->raster->pixel(4, 4).r == 80 * 257 &&
              d.data.active_plane()->raster->pixel(7, 4).r == 80 * 257 &&
              d.data.active_plane()->raster->pixel(8, 4).r == 100 * 257,
          "literal inverse mapping has half-open boundaries");
    for (double dpi : {50., 400.}) {
        auto bits = std::make_shared<BinaryMask>(32, 32);
        bits->set(1, 2);
        d = Document(data);
        d.region_selection = {SelectionLayerState::Mask, {0, 2, 3, 1}, {2, 0}, bits, {32, 32}};
        d.region_selection.carrier_dpi = dpi;
        check(d.apply_contrast_filter(dark()).changed_pixels == 2 &&
                  d.data.active_plane()->raster->pixel(6, 4).r == 80 * 257 &&
                  d.data.active_plane()->raster->pixel(7, 4).r == 80 * 257 &&
                  d.data.active_plane()->raster->pixel(5, 4).r == 100 * 257,
              "mask tests q-delta in original carrier pixels, independently of carrier DPI");
    }
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        d = Document(data);
        d.region_selection = {state, {1000, 1000, 0, 0}, {1000, 1000}, {}, {32, 32}};
        check(d.apply_contrast_filter(dark()).applied() && d.data.active_plane()->raster->pixel(4, 4).r == 80 * 257,
              "state0 and1 ignore stored bbox/origin in the worker");
    }
    d = Document(source());
    d.region_selection = rectangle_selection({100, 100, 1, 1});
    check(d.apply_contrast_filter(dark()).status == FilterDriverStatus::WorkerFailed &&
              d.data.active_plane()->raster->tiles.empty() && !d.modified() && !d.can_undo(),
          "empty selected ROI restores entry allocation and empty prebind creates no dirty/history");
}
Document failure() {
    auto data = source();
    gray(*data.active_plane()->raster, 3, 3);
    auto low = child(8);
    data.layers[0].planes.push_back(low);
    auto later = child();
    gray(*later.raster, 3, 3);
    data.layers[0].planes.push_back(later);
    return Document(data);
}
void preview_history_and_refusal() {
    auto d = failure();
    d.transact("future", [](DocumentData& data) { data.layers[0].common.name = {9}; });
    d.undo();
    const auto r = d.apply_contrast_filter(dark());
    check(r.status == FilterDriverStatus::WorkerFailed && r.changed_pixels == 1 &&
              d.data.active_plane()->raster->pixel(3, 3).r == 80 * 257 &&
              d.data.layers[0].planes[2].raster->pixel(3, 3).r == 100 * 257 && d.can_redo() && !d.can_undo(),
          "later low-depth false preserves first writes/Redo and stops later siblings without history");
    d = failure();
    auto preview = d.capture_filter_preview(kind);
    const auto before = encode_cel(d.data);
    check(preview.run(dark()).status == FilterDriverStatus::WorkerFailed && preview.ready() &&
              encode_cel(d.data) == before,
          "normal false produces a private ready cache");
    auto alias = preview;
    check(d.commit_filter_preview(preview).applied() && d.can_undo() && !alias.ready() && alias.run(dark()).rejected(),
          "cached normal false is accepted as1219 and consumes aliases");
    d.undo();
    check(d.data.active_plane()->raster->pixel(3, 3).r == 100 * 257, "cached typed history restores baseline");
    d = failure();
    preview = d.capture_filter_preview(kind);
    preview.run(dark(), false);
    check(d.commit_filter_preview(preview).status == FilterDriverStatus::WorkerFailed && !d.can_undo(),
          "preview-disabled false retains ordinary status/history policy");
    auto base = Document(source());
    gray(*base.data.active_plane()->raster, 3, 3);
    const auto original = encode_cel(base.data);
    long allocations{};
    {
        auto copy = base;
        hooks::count = 0;
        hooks::counting = true;
        copy.apply_contrast_filter(dark());
        hooks::counting = false;
        allocations = hooks::count;
    }
    for (long i = 0; i < allocations; ++i) {
        auto copy = base;
        hooks::fail = i;
        const auto result = copy.apply_contrast_filter(dark());
        hooks::fail = -1;
        check(result.rejected() && encode_cel(copy.data) == original && !copy.modified() && !copy.can_undo(),
              "allocation refusal across capture computation and history leaves all live state unchanged");
    }
    d = base;
    auto request = dark();
    hooks::context = &request;
    hooks::action = +[](void* p) { static_cast<ContrastSettings*>(p)->brightness = 0; };
    d.apply_contrast_filter(request);
    check(request.brightness == 0 && d.data.active_plane()->raster->pixel(3, 3).r == 80 * 257,
          "Document entry freezes settings before capture allocations");
    d = base;
    preview = d.capture_filter_preview(kind);
    preview.run(dark());
    d.set_region_selection(d.region_selection);
    check(d.commit_filter_preview(preview).rejected() && encode_cel(d.data) == original && !d.can_undo(),
          "equal selection generation drift rejects stale ready output");
    d = base;
    std::stop_source stop;
    stop.request_stop();
    check(d.apply_contrast_filter(dark(), stop.get_token()).cancelled() && encode_cel(d.data) == original &&
              !d.can_undo(),
          "pre-cancel preserves bytes and history");
    d = base;
    auto huge = child(32, 8192, 8192);
    d.data.layers[0].planes.push_back(huge);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    preview = d.capture_filter_preview(kind);
    const auto snapshot = encode_cel(d.data);
    check(preview.run(dark()).applied() && preview.ready() && encode_cel(d.data) == snapshot && !d.modified() &&
              !d.can_undo(),
          "a one-pixel preview on large sparse siblings stays private until commit");
}
}  // namespace
int main() {
    try {
        admission_and_status();
        word_and_physical_bytes();
        inverse_selection();
        preview_history_and_refusal();
        std::cout << checks << " Contrast Document checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::action = nullptr;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
