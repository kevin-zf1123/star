#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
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
constexpr std::array kinds{FilterKind::SharpSoft, FilterKind::SharpHard, FilterKind::BlurSoft, FilterKind::BlurHard};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
DocumentData source(int depth = 32, int width = 3, int height = 3) {
    auto data = make_document(width, height, depth, 100);
    data.layers[0].common.flags[2] = 1;
    data.active_plane()->common.flags[2] = 1;
    data.active_plane()->pixels_changed = false;
    return data;
}
DocumentData impulse(int depth = 32) {
    auto data = source(depth);
    auto& r = *data.active_plane()->raster;
    for (int y = 0; y < 3; ++y)
        for (int x = 0; x < 3; ++x)
            r.set_pixel(x, y, depth == 32 ? Pixel::rgba8(0, 0, 0, 0) : Pixel{0, 0, 0, 0});
    r.set_pixel(1, 1, depth == 32 ? Pixel::rgba8(100, 100, 100, 80) : Pixel{1000, 1000, 1000, 800});
    return data;
}
void admission_and_depths() {
    for (auto kind : kinds) {
        for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
            auto data = source();
            data.layers[0].family = family;
            data.active_plane()->common.opacity_mode = 4;
            check(can_apply_document_filter(data, kind) &&
                      document_filter_executes_on_layer(kind, family) == (family != 0x10000400),
                  "fixed presets use A5 query including current mode4 and P4 execution");
        }
        for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
            auto data = source();
            data.layers[0].family = family;
            check(!can_apply_document_filter(data, kind), "fixed query excludes secondary/Shape families");
        }
        for (int depth : {1, 2, 8, 16})
            for (bool present : {false, true}) {
                auto data = source(depth);
                if (present)
                    data.active_plane()->raster->tiles[{0, 0}] =
                        std::make_shared<Bytes>(data.active_plane()->raster->tile_bytes(), 0x79);
                const auto original = data.active_plane()->raster->tiles;
                Document d(data);
                const auto r = d.apply_fixed_convolution_filter(kind);
                check(r.applied() && !r.changed_pixels && !r.storage_changed &&
                          d.data.active_plane()->raster->tiles == original && d.can_undo() && d.modified(),
                      "low-depth worker true ignores rejected copyback and records successful unchanged history");
                d.undo();
                const auto& restored = d.data.active_plane()->raster->tiles;
                bool exact = restored.size() == original.size();
                for (const auto& [key, bytes] : original) {
                    const auto found = restored.find(key);
                    exact = exact && found != restored.end() && *found->second == *bytes;
                }
                check(exact, "typed low-depth identity Undo preserves exact bytes and sparse topology");
            }
        for (int depth : {24, 32, 64}) {
            Document d(source(depth, 257, 257));
            d.region_selection = rectangle_selection({1000, 1000, 1, 1});
            const auto r = d.apply_fixed_convolution_filter(kind);
            check(r.applied() && r.storage_changed && d.can_undo() &&
                      d.data.active_plane()->raster->tiles.size() == (depth == 24 ? 1u : 4u),
                  "copyback empty ROI still returns worker true and keeps typed00 or full-page read backing");
            for (const auto& [tile, bytes] : d.data.active_plane()->raster->tiles)
                check(bytes->front() == 255 && bytes->back() == (depth == 24 ? 255 : 0),
                      "missing source blocks retain complete typed physical clear");
            d.undo();
            check(d.data.active_plane()->raster->tiles.size() == (depth == 24 ? 1u : 4u),
                  "empty ordinary binding history leaves storage outside its replay range");
        }
        Document bad(source());
        check(bad.apply_fixed_convolution_filter(FilterKind::Hsv).rejected() && !bad.modified() && !bad.can_undo(),
              "fixed convenience rejects nonpreset kind atomically");
    }
}
void literal_kernels() {
    constexpr int byte_center[]{144, 255, 50, 25}, byte_alpha[]{115, 240, 40, 20}, byte_edge[]{0, 0, 12, 12},
        byte_edge_alpha[]{0, 0, 10, 10}, byte_corner[]{1, 0, 0, 6}, byte_corner_alpha[]{0, 0, 0, 5};
    constexpr int word_center[]{1440, 3000, 500, 250}, word_alpha[]{1152, 2400, 400, 200}, word_edge[]{0, 0, 125, 125},
        word_edge_alpha[]{0, 0, 100, 100}, word_corner[]{10, 0, 0, 62}, word_corner_alpha[]{8, 0, 0, 50};
    for (std::size_t i = 0; i < kinds.size(); ++i)
        for (int depth : {32, 64})
            for (int mode : {0, 4, 5}) {
                auto data = impulse(depth);
                data.active_plane()->common.opacity_mode = mode;
                const auto original = *data.active_plane()->raster;
                Document d(data);
                const auto r = d.apply_fixed_convolution_filter(kinds[i]);
                const auto channel = [&](int byte, int word) { return std::uint16_t(depth == 32 ? byte * 257 : word); };
                const auto center = channel(mode == 4 ? 100 : byte_center[i], mode == 4 ? 1000 : word_center[i]);
                const int edge = mode == 4 ? 0 : channel(byte_edge[i], word_edge[i]),
                          corner = mode == 4 ? 0 : channel(byte_corner[i], word_corner[i]);
                check(r.applied() && d.data.active_plane()->raster->pixel(1, 1) ==
                                         Pixel{center, center, center, channel(byte_alpha[i], word_alpha[i])},
                      "independent impulse center uses exact preset divisor with alpha-only mode4");
                check(d.data.active_plane()->raster->pixel(0, 1) ==
                              Pixel{std::uint16_t(edge), std::uint16_t(edge), std::uint16_t(edge),
                                    channel(byte_edge_alpha[i], word_edge_alpha[i])} &&
                          d.data.active_plane()->raster->pixel(0, 0) ==
                              Pixel{std::uint16_t(corner), std::uint16_t(corner), std::uint16_t(corner),
                                    channel(byte_corner_alpha[i], word_corner_alpha[i])},
                      "independent edge/corner literals retain signed clamp and clipped replicated borders");
                d.undo();
                check(d.data.active_plane()->raster->same_pixels(original),
                      "fixed typed Undo restores all packed source channels");
            }
}
void selection_and_sparse() {
    auto data = source(32, 8, 1);
    auto& r = *data.active_plane()->raster;
    for (int x = 0; x < 8; ++x)
        r.set_pixel(x, 0, Pixel::rgba8(x == 2 ? 100 : 0, x == 2 ? 100 : 0, x == 2 ? 100 : 0, 0));
    data.active_plane()->common.resolution = 200;
    r.resolution = 75;
    for (auto state : {SelectionLayerState::Rectangle, SelectionLayerState::Mask, SelectionLayerState::VectorIndicated})
        for (double dpi : {25., 400.}) {
            Document d(data);
            auto bits = std::make_shared<BinaryMask>(8, 1);
            bits->set(1, 0);
            d.region_selection = {state, {1, 0, 1, 1}, {}, bits, {8, 1}};
            d.region_selection.carrier_dpi = dpi;
            const auto result = d.apply_fixed_convolution_filter(FilterKind::BlurHard);
            check(result.applied() && result.changed_pixels == 2 &&
                      d.data.active_plane()->raster->pixel(2, 0) == Pixel::rgba8(50, 50, 50, 0) &&
                      d.data.active_plane()->raster->pixel(3, 0) == Pixel::rgba8(25, 25, 25, 0) &&
                      d.data.active_plane()->raster->pixel(1, 0) == Pixel::rgba8(0, 0, 0, 0),
                  "fixed copyback uses inverse Common-DPI q-delta mask after full-source convolution");
        }
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        Document d(impulse());
        d.region_selection = {state, {100, 100, 0, 0}, {100, 100}, {}, {3, 3}};
        check(d.apply_fixed_convolution_filter(FilterKind::BlurSoft).applied() &&
                  d.data.active_plane()->raster->pixel(1, 1) == Pixel::rgba8(50, 50, 50, 40),
              "fixed state0/1 ignore stored worker bounds");
    }
    for (int depth : {32, 64}) {
        auto sparse = source(depth, 257, 257);
        const auto stride = depth / 8;
        auto bytes = std::make_shared<Bytes>(sparse.active_plane()->raster->tile_bytes(), 0x79);
        sparse.active_plane()->raster->tiles[{1, 1}] = bytes;
        Document d(sparse);
        d.region_selection = rectangle_selection({1000, 1000, 1, 1});
        check(d.apply_fixed_convolution_filter(FilterKind::BlurHard).applied() &&
                  d.data.active_plane()->raster->tiles.size() == 4 &&
                  d.data.active_plane()->raster->tiles.at({1, 1}) == bytes && bytes->back() == 0x79 &&
                  bytes->at(stride) == 0x79,
              "full read materialization preserves existing edge tile and physical padding when copyback is empty");
    }
    Document tail(source(24, 256, 256));
    const auto original = encode_cel(tail.data);
    check(tail.apply_fixed_convolution_filter(FilterKind::BlurSoft).rejected() && encode_cel(tail.data) == original &&
              !tail.modified(),
          "admitted RGB24 physical tail atomically refuses entry allocation");
    auto bits = std::make_shared<BinaryMask>(256, 256);
    tail.region_selection = {SelectionLayerState::Mask, {0, 0, 256, 256}, {}, bits, {256, 256}};
    check(tail.apply_fixed_convolution_filter(FilterKind::BlurSoft).applied() &&
              tail.data.active_plane()->raster->tiles.size() == 1,
          "zero actual mask suppresses RGB24 fourth-byte access while worker remains true");
}
void history_and_refusal() {
    auto data = impulse();
    data.layers[0].planes.push_back(source(8).layers[0].planes[0]);
    data.layers[0].planes.push_back(data.layers[0].planes[0]);
    Document d(data);
    check(d.apply_fixed_convolution_filter(FilterKind::BlurHard).applied() &&
              d.data.layers[0].planes[2].raster->pixel(1, 1) == Pixel::rgba8(25, 25, 25, 20) && d.can_undo(),
          "low-depth true continues to later marked sibling and records a single history item");
    auto first = source(32, 4, 1);
    for (int x = 0; x < 4; ++x)
        first.active_plane()->raster->set_pixel(x, 0,
                                                Pixel::rgba8(x == 1 ? 100 : 0, x == 1 ? 100 : 0, x == 1 ? 100 : 0, 0));
    auto second = source(32, 8, 1).layers[0].planes[0];
    second.common.resolution = 200;
    second.raster->resolution = 75;
    for (int x = 0; x < 8; ++x)
        second.raster->set_pixel(x, 0, Pixel::rgba8(x == 2 ? 100 : 0, x == 2 ? 100 : 0, x == 2 ? 100 : 0, 0));
    first.layers[0].planes.push_back(second);
    for (bool cached : {false, true}) {
        d = Document(first);
        d.region_selection = rectangle_selection({1, 0, 1, 1});
        auto preview = d.capture_filter_preview(FilterKind::BlurHard);
        check(preview.run(std::monostate{}, cached).applied() && d.commit_filter_preview(preview).applied(),
              "fixed ordinary/cached mixed-DPI publication succeeds");
        d.undo();
        check(d.data.active_plane()->raster->pixel(1, 0).r == 100 * 257 &&
                  d.data.layers[0].planes[1].raster->pixel(2, 0).r == (cached ? 100 : 50) * 257,
              "fixed typed history retains ordinary child0 and cached per-child replay windows");
    }
    const Document base(impulse());
    const auto original = encode_cel(base.data);
    long allocations{};
    {
        d = base;
        hooks::count = 0;
        hooks::counting = true;
        d.apply_fixed_convolution_filter(FilterKind::BlurHard);
        hooks::counting = false;
        allocations = hooks::count;
    }
    for (long i = 0; i < allocations; ++i) {
        d = base;
        hooks::fail = i;
        const auto result = d.apply_fixed_convolution_filter(FilterKind::BlurHard);
        hooks::fail = -1;
        check(result.rejected() && encode_cel(d.data) == original && !d.modified() && !d.can_undo(),
              "allocation refusal through full convolution and history preserves complete live source");
    }
    d = Document(source(32, 257, 257));
    auto preview = d.capture_filter_preview(FilterKind::BlurHard);
    std::stop_source stop;
    hooks::watched = d.data.active_plane()->raster->tile_bytes();
    hooks::cancel = &stop;
    hooks::fired = false;
    const auto cancelled = preview.run(std::monostate{}, false, stop.get_token());
    hooks::cancel = nullptr;
    check(hooks::fired && cancelled.cancelled() && !preview.ready() && d.data.active_plane()->raster->tiles.empty() &&
              !d.modified(),
          "cancellation during full-page source materialization remains private");
    d = base;
    d.data.layers[0].planes.push_back(source(32, 8192, 8192).layers[0].planes[0]);
    preview = d.capture_filter_preview(FilterKind::BlurHard);
    const auto full = encode_cel(d.data);
    check(preview.run(std::monostate{}).rejected() && !preview.ready() && encode_cel(d.data) == full && !d.modified(),
          "shared work refusal discards prior private siblings");
}
}  // namespace
int main() {
    try {
        admission_and_depths();
        literal_kernels();
        selection_and_sparse();
        history_and_refusal();
        std::cout << checks << " fixed Document checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        hooks::fail = -1;
        hooks::counting = false;
        hooks::cancel = nullptr;
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
