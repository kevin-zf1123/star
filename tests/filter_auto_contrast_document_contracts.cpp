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
constexpr auto kind = FilterKind::AutoContrast;
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
DocumentData source(int depth = 32, int width = 2, int height = 2, double dpi = 100) {
    auto data = make_document(width, height, depth, dpi);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
void put(Raster& image, int x, int y, unsigned value, unsigned alpha = 65535) {
    if (image.depth != 24) {
        const auto v = std::uint16_t(value);
        image.set_pixel(x, y,
                        image.depth == 64 ? Pixel{v, v, v, std::uint16_t(alpha)}
                                          : Pixel::rgba8(value, value, value, alpha / 257));
        return;
    }
    auto& bytes = image.tiles[{x / 256, y / 256}];
    if (!bytes)
        bytes = std::make_shared<Bytes>(image.tile_bytes(), 255);
    const auto at = (std::size_t(y % 256) * 256 + x % 256) * 3;
    std::fill_n(bytes->begin() + at, 3, std::uint8_t(value));
}
DocumentData uniform(int depth = 32, int width = 2, int height = 2, unsigned value = 65535) {
    auto data = source(depth, width, height);
    auto& image = *data.active_plane()->raster;
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            put(image, x, y, depth == 64 ? value : value / 257);
    return data;
}
void admission_and_status() {
    for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(can_apply_document_filter(data, kind) &&
                  document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
              "AutoContrast separates A5 query and P4 execution");
        data.active_plane()->common.opacity_mode = 4;
        check(!can_apply_document_filter(data, kind),
              "AutoContrast query refuses current mode4 for every admitted owner family");
        Document d(data);
        check(d.apply_auto_contrast_filter().rejected() && !d.modified() && !d.can_undo(),
              "current mode4 refuses before document mutation");
    }
    for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
        auto data = source();
        data.layers[0].family = family;
        check(!can_apply_document_filter(data, kind), "secondary Dust families do not admit AutoContrast");
    }
    for (int depth : {1, 2, 8, 16}) {
        auto data = source(depth);
        auto bytes = std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
        data.active_plane()->raster->tiles[{0, 0}] = bytes;
        Document d(data);
        const auto before = *bytes;
        check(d.apply_auto_contrast_filter().status == FilterDriverStatus::WorkerFailed &&
                  d.data.active_plane()->raster->tiles.at({0, 0}) == bytes && *bytes == before && d.modified() &&
                  !d.can_undo(),
              "low-depth statistics followed by normal false restore exact backing and retain preBind dirty only");
    }
    for (int depth : {1, 2, 8, 16}) {
        auto data = source(depth);
        data.layers[0].common.resolution = 1e308;
        data.active_plane()->common.resolution = 1e-308;
        Document d(data);
        d.region_selection = rectangle_selection({0, 0, 1, 1});
        check(d.apply_auto_contrast_filter().status == FilterDriverStatus::WorkerFailed &&
                  d.data.active_plane()->raster->tiles.empty(),
              "low-depth normal false precedes final inverse-DPI geometry that this depth never consumes");
    }
    for (int depth : {24, 32, 64}) {
        Document d(uniform(depth));
        const auto before = *d.data.active_plane()->raster;
        const auto r = d.apply_auto_contrast_filter();
        check(r.applied() && r.changed_pixels == 4 && d.can_undo() &&
                  d.data.active_plane()->raster->pixel(1, 1) == Pixel::rgba8(0, 0, 0),
              "all-white statistics map to black with native BOOL history at all supported depths");
        d.undo();
        check(d.data.active_plane()->raster->same_pixels(before) && d.modified(),
              "typed AutoContrast Undo restores source and retains native dirty");
        d.redo();
        check(d.data.active_plane()->raster->pixel(1, 1) == Pixel::rgba8(0, 0, 0),
              "typed AutoContrast Redo restores mapped pixels");
    }
    for (int depth : {24, 32, 64}) {
        Document d(source(depth, 257, 1));
        const auto r = d.apply_auto_contrast_filter();
        check(r.applied() && r.storage_changed && r.changed_pixels == (depth == 24 ? 257u : 0u) &&
                  d.data.active_plane()->raster->tiles.size() == 2 && d.can_undo(),
              "full-source statistics retain every missing logical tile and storage-only history");
        d.undo();
        check(d.data.active_plane()->raster->tiles.empty(), "storage Undo removes all statistical backing");
    }
    auto data = uniform(32, 2, 2, 42 * 257);
    const auto backing = data.active_plane()->raster->tiles.at({0, 0});
    Document d(data);
    const auto identity = d.apply_auto_contrast_filter();
    check(identity.applied() && !identity.changed_pixels && !identity.storage_changed && d.can_undo() &&
              d.data.active_plane()->raster->tiles.at({0, 0}) == backing,
          "identity output still records native BOOL history while retaining source COW pointer");
    data = uniform();
    auto other = data.layers[0].planes[0];
    data.layers[0].planes.push_back(other);
    data.layers[0].planes[0].common.runtime_operable = false;
    data.layers[0].planes[0].common.flags[0] = 1;
    d = Document(data);
    check(d.apply_auto_contrast_filter().changed_pixels == 8,
          "marked execution includes a busy child when another child admits query");
    data.layers[0].common.flags[2] = 0;
    d = Document(data);
    check(d.apply_auto_contrast_filter().status == FilterDriverStatus::Skipped && d.modified() && !d.can_undo(),
          "owner without mark retains all-child preBind dirty without running or recording history");
    data = uniform();
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    data.layers[0].planes[1].common.opacity_mode = 4;
    d = Document(data);
    check(d.apply_auto_contrast_filter().applied() &&
              d.data.active_plane()->raster->pixel(0, 0) == Pixel::rgba8(0, 0, 0) &&
              d.data.layers[0].planes[1].raster->pixel(0, 0) == Pixel::rgba8(255, 255, 255, 0),
          "marked mode4 sibling consumes the red table for alpha despite the current-mode query restriction");
}
void precision_and_selection() {
    constexpr unsigned input[]{50, 51, 70, 200, 201, 130}, byte24[]{0, 1, 33, 252, 253, 134},
        byte32[]{63, 64, 88, 252, 253, 163}, word64[]{16319, 16645, 22847, 65278, 65535, 42430};
    for (int depth : {24, 32, 64}) {
        auto data = source(depth, 3, 2);
        for (int i = 0; i < 6; ++i)
            put(*data.active_plane()->raster, i % 3, i / 3, input[i] * (depth == 64 ? 257 : 1));
        data.active_plane()->common.resolution = 200;
        data.active_plane()->raster->resolution = 75;
        Document d(data);
        check(d.apply_auto_contrast_filter().applied(),
              "AutoContrast accepts independent positive Common and raster DPI");
        for (int i = 0; i < 6; ++i) {
            const auto v = std::uint16_t(depth == 64 ? word64[i] : (depth == 24 ? byte24[i] : byte32[i]) * 257);
            check(d.data.active_plane()->raster->pixel(i % 3, i / 3) == Pixel{v, v, v, 65535},
                  "literal transposed statistics retain depth-specific out-of-range getters and full-WORD output");
        }
    }
    auto data = uniform(64, 5, 5);
    int i{};
    for (unsigned v = 250; v <= 260; ++v, ++i)
        put(*data.active_plane()->raster, i % 5, i / 5, v);
    for (unsigned v = 1000; v <= 1010; ++v, ++i)
        put(*data.active_plane()->raster, i % 5, i / 5, v);
    for (unsigned v : {63748u, 63749u}) {
        put(*data.active_plane()->raster, i % 5, i / 5, v);
        ++i;
    }
    Document word(data);
    check(word.apply_auto_contrast_filter().applied() &&
              word.data.active_plane()->raster->pixel(3, 4) == Pixel{63499, 63499, 63499, 65535},
          "ordinary64 uses real WORD tables and preserves nonzero low bytes");
    data = source(32, 8, 8);
    data.active_plane()->common.resolution = 200;
    data.active_plane()->raster->resolution = 75;
    for (int x : {3, 4, 5, 6, 7})
        put(*data.active_plane()->raster, x, 4, 255);
    for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated})
        for (double dpi : {25., 400.}) {
            auto bits = std::make_shared<BinaryMask>(8, 8);
            bits->set(1, 2);
            Document d(data);
            d.region_selection = {state, {0, 2, 3, 1}, {2, 0}, bits, {8, 8}};
            d.region_selection.carrier_dpi = dpi;
            check(d.apply_auto_contrast_filter().changed_pixels == 2 &&
                      d.data.active_plane()->raster->pixel(6, 4).r == 0 &&
                      d.data.active_plane()->raster->pixel(7, 4).r == 0 &&
                      d.data.active_plane()->raster->pixel(5, 4).r == 65535,
                  "inverse Common-DPI mask tests original carrier bits independently of raster/carrier DPI");
        }
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        Document d(uniform());
        d.region_selection = {state, {100, 100, 0, 0}, {100, 100}, {}, {2, 2}};
        check(d.apply_auto_contrast_filter().changed_pixels == 4,
              "native state0/1 ignore bbox and origin during statistics and final application");
    }
    Document empty(source(32, 257, 1));
    auto bits = std::make_shared<BinaryMask>(257, 1);
    empty.region_selection = {SelectionLayerState::Mask, {0, 0, 1, 1}, {}, bits, {257, 1}};
    const auto r = empty.apply_auto_contrast_filter();
    check(r.applied() && r.storage_changed && !r.changed_pixels && empty.can_undo() &&
              empty.data.active_plane()->raster->tiles.size() == 2,
          "nonempty ROI with a zero-bit mask still retains statistics and native BOOL history");
    data = uniform(24, 256, 256);
    Document tail(data);
    const auto original = encode_cel(tail.data);
    check(tail.apply_auto_contrast_filter().rejected() && encode_cel(tail.data) == original && !tail.modified() &&
              !tail.can_undo(),
          "late RGB24 fourth-byte refusal discards all private statistics and earlier writes");
}
Document failure() {
    auto data = uniform();
    auto low = source(8).layers[0].planes[0];
    data.layers[0].planes.push_back(low);
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    return Document(data);
}
void history_and_refusal() {
    auto d = failure();
    d.transact("future", [](DocumentData& value) { value.layers[0].common.name = {9}; });
    d.undo();
    const auto r = d.apply_auto_contrast_filter();
    check(r.status == FilterDriverStatus::WorkerFailed && r.changed_pixels == 4 &&
              d.data.active_plane()->raster->pixel(0, 0).r == 0 && d.data.layers[0].planes[1].raster->tiles.empty() &&
              d.data.layers[0].planes[2].raster->pixel(0, 0).r == 65535 && d.can_redo() && !d.can_undo(),
          "normal later false restores its child, retains earlier writes/Redo and skips later siblings");
    d = failure();
    auto preview = d.capture_filter_preview(kind);
    check(preview.run(std::monostate{}).status == FilterDriverStatus::WorkerFailed && preview.ready() &&
              d.data.active_plane()->raster->pixel(0, 0).r == 65535,
          "normal false stays ready and private until acceptance");
    auto alias = preview;
    check(d.commit_filter_preview(preview).applied() && d.can_undo() && !alias.ready() &&
              alias.run(std::monostate{}).rejected(),
          "cached normal false accepts1219 and consumes every alias");
    d.undo();
    check(d.data.active_plane()->raster->pixel(0, 0).r == 65535, "cached false typed history restores its source");
    d = failure();
    preview = d.capture_filter_preview(kind);
    preview.run(std::monostate{}, false);
    check(d.commit_filter_preview(preview).status == FilterDriverStatus::WorkerFailed && !d.can_undo(),
          "preview-disabled false retains ordinary status and history policy");
    auto data = uniform(32, 4, 4);
    auto second = uniform(32, 8, 8).layers[0].planes[0];
    second.common.resolution = 200;
    second.raster->resolution = 75;
    data.layers[0].planes.push_back(second);
    for (bool cached : {false, true}) {
        d = Document(data);
        d.region_selection = rectangle_selection({1, 1, 1, 1});
        preview = d.capture_filter_preview(kind);
        check(preview.run(std::monostate{}, cached).applied() && d.commit_filter_preview(preview).applied(),
              "mixed-DPI AutoContrast prepares and accepts both history profiles");
        d.undo();
        check(d.data.active_plane()->raster->pixel(1, 1).r == 65535 &&
                  d.data.layers[0].planes[1].raster->pixel(2, 2).r == (cached ? 65535 : 0),
              "ordinary common child0 ROI and cached per-child ROI replay distinct native windows");
    }
    for (int depth : {1, 2, 8, 16, 32}) {
        d = Document(source(depth, 257, 1));
        d.region_selection = rectangle_selection({1000, 0, 1, 1});
        preview = d.capture_filter_preview(kind);
        std::stop_source stop;
        hooks::watched = d.data.active_plane()->raster->tile_bytes();
        hooks::cancel = &stop;
        hooks::fired = false;
        const auto result = preview.run(std::monostate{}, false, stop.get_token());
        hooks::cancel = nullptr;
        check(
            hooks::fired && result.cancelled() && !preview.ready() && d.data.active_plane()->raster->tiles.empty() &&
                !d.modified(),
            "even low-depth or empty final ROI statistics allocate privately and remain cancellable before normal false");
    }
    d = Document(source());
    d.region_selection = rectangle_selection({100, 100, 1, 1});
    check(d.apply_auto_contrast_filter().status == FilterDriverStatus::WorkerFailed &&
              d.data.active_plane()->raster->tiles.empty() && !d.modified() && !d.can_undo(),
          "empty final ROI discards statistics and empty preBind adds no dirty or history");
    for (int depth : {8, 32}) {
        d = Document(source(depth, 8192, 4096));
        d.region_selection = rectangle_selection({9000, 0, 1, 1});
        check(d.apply_auto_contrast_filter().status == FilterDriverStatus::WorkerFailed && !d.modified() &&
                  d.data.active_plane()->raster->tiles.empty(),
              "empty final ROI discards full-source statistics for a large sparse image");
    }
    const Document base(uniform());
    const auto original = encode_cel(base.data);
    long allocations{};
    {
        d = base;
        hooks::count = 0;
        hooks::counting = true;
        d.apply_auto_contrast_filter();
        hooks::counting = false;
        allocations = hooks::count;
    }
    for (long i = 0; i < allocations; ++i) {
        d = base;
        hooks::fail = i;
        const auto result = d.apply_auto_contrast_filter();
        hooks::fail = -1;
        check(result.rejected() && encode_cel(d.data) == original && !d.modified() && !d.can_undo(),
              "allocation refusal across AutoContrast capture, statistics, mapping and history is atomic");
    }
    d = base;
    preview = d.capture_filter_preview(kind);
    preview.run(std::monostate{});
    d.set_region_selection(d.region_selection);
    check(d.commit_filter_preview(preview).rejected() && encode_cel(d.data) == original && !d.can_undo(),
          "equal-value selection generation change rejects stale AutoContrast acceptance");
    d = base;
    preview = d.capture_filter_preview(kind);
    check(preview.run(ContrastSettings{}).rejected() && !preview.ready(),
          "AutoContrast preview refuses settings for another kind");
    d = base;
    std::stop_source stop;
    stop.request_stop();
    check(d.apply_auto_contrast_filter(stop.get_token()).cancelled() && encode_cel(d.data) == original && !d.modified(),
          "pre-cancel preserves complete live document/history");
    d = base;
    d.data.layers[0].planes.push_back(source(32, 8192, 4096).layers[0].planes[0]);
    d.region_selection = rectangle_selection({0, 0, 1, 1});
    preview = d.capture_filter_preview(kind);
    const auto snapshot = encode_cel(d.data);
    check(preview.run(std::monostate{}).applied() && preview.ready() && encode_cel(d.data) == snapshot &&
              !d.modified() && !d.can_undo(),
          "a one-pixel preview on large sparse siblings stays private until commit");
}
}  // namespace
int main() {
    try {
        admission_and_status();
        precision_and_selection();
        history_and_refusal();
        std::cout << checks << " AutoContrast Document checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::cancel = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
