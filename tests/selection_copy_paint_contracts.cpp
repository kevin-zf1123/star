#include "retas/clipboard.hpp"
#include "retas/fill.hpp"
#include "../src/document/selection/selection_copy.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "../src/document/modal_document_guard.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
namespace {
int checks{};
long fail_after = -1;
std::size_t hook_size{};
int skip{};
bool fired{};
std::stop_source* cancelled{};
SelectionCopyOptions* changed_options{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
DocumentData fixture(int primary_depth = 32, int line_depth = 32, int w = 8, int h = 8,
                     std::uint32_t family = 0x11000800) {
    auto d = make_document(w, h);
    auto& l = d.layers[0];
    l.family = family;
    l.common.depth = primary_depth;
    l.common.flags[2] = 1;
    auto& p = l.planes[0];
    p.family = 0x12100001;
    p.common.flags[2] = 1;
    p.common.depth = primary_depth;
    p.raster = Raster(w, h, primary_depth);
    auto line = p;
    line.family = family == 0x11000800 ? 0x11110002 : 0x11110001;
    line.common.runtime_identity = next_element_identity();
    line.common.flags[2] = 0;
    line.common.depth = line_depth;
    line.raster = Raster(w, h, line_depth);
    l.planes.push_back(std::move(line));
    return d;
}
const Raster& paint(const SelectionCopyPacket& p) {
    return *p.layers->front().planes[0].raster;
}
void ordering() {
    for (int depth : {32, 64})
        for (int state : {1, 2, 3, 4}) {
            auto data = fixture(depth, depth);
            auto& p = data.layers[0].planes[0];
            p.common.opacity_mode = 5;
            p.raster->set_pixel(2, 2, Pixel::rgba8(255, 255, 255, 128));
            p.raster->set_pixel(3, 2, Pixel::rgba8(255, 255, 255, 128));
            auto& line = data.layers[0].planes[1];
            line.raster->set_pixel(2, 2, Pixel::rgba8(0, 0, 0, 128));
            line.raster->set_pixel(3, 2, Pixel::rgba8(0, 0, 0, 128));
            line.common.color = 0xffff0000ffff0000ull;
            line.common.opacity = 0;
            line.common.opacity_mode = 4;
            line.common.x = 91;
            line.common.y = -92;
            line.common.resolution = 72;
            line.raster->resolution = 72;
            auto mask = std::make_shared<BinaryMask>(8, 8);
            mask->set(2, 2);
            RegionSelection selected{SelectionLayerState(state), {2, 2, 2, 1}, {}, mask, {8, 8}};
            Document d(data);
            d.set_region_selection(selected);
            const auto before = d.data;
            auto packet = d.copy_selection();
            const auto expected = depth == 32 ? Pixel::rgba8(85, 85, 85, 192) : Pixel{0x551d, 0x551d, 0x551d, 0xc080};
            check(paint(*packet).pixel(2, 2) == expected,
                  "native fold blends before white key; companion DPI/XY/tint/mode/density do not affect sampling");
            check(state <= 2 ? paint(*packet).pixel(3, 2) == expected : paint(*packet).pixel(3, 2) == Pixel{},
                  "forward mask runs after companion fold and cannot leak unselected line pixels");
            check(packet->layers->front().planes.size() == 1 &&
                      packet->layers->front().planes[0].family == 0x12100001 &&
                      modal_detail::data_same(d.data, before) && d.region_selection == selected && !d.can_undo() &&
                      !d.modified(),
                  "folded companion is not independently exported and source selection/history/artwork are preserved");
            auto imported = prepare_plain_paste(make_document(16, 16), *packet);
            check(imported.floating->kind == FloatingKind::General,
                  "receiver without PaintMono owner reclassifies copied PaintMono as General");
            auto receiver = fixture();
            imported = prepare_plain_paste(receiver, *packet);
            check(imported.floating->kind == FloatingKind::PaintMono,
                  "receiver PaintMono presence classifies holder independently of COPY packet");
        }
}
void gates() {
    for (int gate = 0; gate < 8; ++gate) {
        auto data = fixture();
        data.layers[0].planes[0].raster->set_pixel(2, 2, Pixel::rgba8(255, 255, 255, 128));
        data.layers[0].planes[1].raster->set_pixel(2, 2, Pixel::rgba8(0, 0, 0, 128));
        SelectionCopyOptions options;
        if (gate == 0)
            options.copy_paint_and_line = 0;
        if (gate == 1)
            data.layers[0].planes[1].common.flags[2] = 1;
        if (gate == 2)
            data.layers[0].planes[1].common.flags[1] = 0;
        if (gate == 3)
            data.layers[0].planes.erase(data.layers[0].planes.begin() + 1);
        if (gate == 4) {
            data.layers[0].family = 0x11001000;
            data.layers[0].planes[1].family = 0x11110001;
        }
        if (gate == 5)
            data.layers[0].planes[0].family = 0x10000001;
        if (gate == 6)
            options.copy_paint_and_line = -7;
        if (gate == 7)
            options.copy_paint_and_line = 17;
        Document d(data);
        d.set_region_selection(full_selection(8, 8));
        const auto p = d.copy_selection(options, {});
        check(paint(*p).pixel(2, 2) == (gate >= 6 ? Pixel::rgba8(85, 85, 85, 192) : Pixel::rgba8(255, 255, 255, 128)),
              "every fold gate is independent and arbitrary nonzero preferences enable it");
    }
    auto data = fixture();
    auto later = data.layers[0].planes[1];
    later.common.runtime_identity = next_element_identity();
    later.raster->set_pixel(2, 2, Pixel::rgba8(0, 0, 0));
    data.layers[0].planes[1].common.flags[1] = 0;
    data.layers[0].planes.push_back(later);
    Document d(data);
    d.set_region_selection(full_selection(8, 8));
    auto p = d.copy_selection();
    check(paint(*p).tiles.empty(), "first matching companion hidden does not search a later visible match");
    data = fixture();
    data.layers[0].planes[1].raster->set_pixel(2, 2, Pixel::rgba8(0, 0, 0));
    auto hidden = data.layers[0];
    hidden.common.runtime_identity = next_element_identity();
    hidden.common.flags[1] = 0;
    data.layers.push_back(hidden);
    d = Document(data);
    d.set_region_selection(full_selection(8, 8));
    p = d.copy_selection();
    check(p->layers->front().planes.size() == 2 && paint(*p).pixel(2, 2) == Pixel::rgba8(0, 0, 0),
          "multi-owner count exports all visible children while eligible unselected companion still folds into paint");
}
void physical() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (bool present : {false, true}) {
            auto data = fixture(64, depth, 257, 1);
            auto& line = *data.layers[0].planes[1].raster;
            if (present)
                selection_detail::store_raw_pixel(line, 256, 0, depth == 24 ? 0xffffff : 0);
            Document d(data);
            d.set_region_selection(full_selection(257, 1));
            auto on = d.copy_selection();
            auto off = d.copy_selection(SelectionCopyOptions{0}, {});
            check(paint(*off).tiles.empty() && paint(*on).tiles.contains({1, 0}) == present,
                  "present companion blocks allocate destination even when alpha/tint/white gates skip all pixels");
            if (present) {
                check(paint(*on).pixel(256, 0) == Pixel{} && paint(*on).tiles.at({1, 0}) != line.tiles.at({1, 0}),
                      "tint-zero/A0/white-skipped fold retains transparent-white independent backing");
            }
        }
    for (int depth : {16, 24}) {
        auto q = fixture(64, depth);
        selection_detail::store_raw_pixel(*q.layers[0].planes[1].raster, 2, 2, depth == 16 ? 0x8080 : 0);
        Document e(q);
        e.set_region_selection(full_selection(8, 8));
        check(paint(*e.copy_selection()).pixel(2, 2) ==
                  (depth == 16 ? Pixel::rgba8(128, 128, 128, 128) : Pixel::rgba8(0, 0, 0)),
              "positive16 gray/alpha and24 opaque black use native Get32 sampling");
    }
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto q = fixture(32, depth, 257, 1);
        selection_detail::store_raw_pixel(*q.layers[0].planes[1].raster, 0, 0, depth == 24 ? 0xffffff : 0);
        Document e(q);
        e.set_region_selection(full_selection(257, 1));
        const auto r = e.copy_selection();
        check(paint(*r).tiles.contains({0, 0}) && !paint(*r).tiles.contains({1, 0}),
              "same-coordinate positive fold does not visit an extra terminal block at256");
    }
    auto data = fixture(64, 64);
    data.layers[0].planes[1].raster->set_pixel(2, 2, {0x12ab, 0x56cd, 0x9aef, 0x80ff});
    Document d(data);
    d.set_region_selection(full_selection(8, 8));
    auto p = d.copy_selection();
    check(paint(*p).pixel(2, 2) == Pixel{0x1212, 0x5656, 0x9a9a, 0x8080},
          "companion64 samples through Get32Fast and permanently drops low bytes");
    for (bool white : {false, true}) {
        auto q = fixture(64, 64);
        q.layers[0].planes[1].raster->set_pixel(
            2, 2, white ? Pixel{0xff00, 0xff23, 0xffa9, 65535} : Pixel{1234, 4321, 5678, 255});
        Document e(q);
        e.set_region_selection(full_selection(8, 8));
        auto r = e.copy_selection();
        check(paint(*r).pixel(2, 2) == Pixel{} && paint(*r).tiles.contains({0, 0}),
              "high-byte-white and high-byte-alpha0 skip after backing materialization");
    }
    data = fixture(32, 32, 257, 1);
    data.layers[0].planes[0].raster->set_pixel(256, 0, {1234, 4321, 5678, 0});
    data.layers[0].planes[0].raster->tiles.at({1, 0})->back() = 73;
    data.layers[0].planes[1].raster->set_pixel(256, 0, {});
    d = Document(data);
    d.set_region_selection(full_selection(257, 1));
    p = d.copy_selection();
    check(paint(*p).tiles.at({1, 0})->back() == 73 &&
              paint(*p).pixel(256, 0) == data.layers[0].planes[0].raster->pixel(256, 0),
          "fold COW retains primary padding and A0 latent channels");
    auto tile = paint(*p).tiles.at({1, 0});
    tile->back() = 11;
    check(d.data.layers[0].planes[0].raster->tiles.at({1, 0})->back() == 73,
          "mutating folded packet storage cannot affect source");
    for (int state : {1, 2, 3}) {
        auto q = fixture(32, 1);
        selection_detail::store_raw_pixel(*q.layers[0].planes[1].raster, 1, 1, 1);
        Document e(q);
        auto mask = std::make_shared<BinaryMask>(8, 8);
        RegionSelection s{SelectionLayerState(state), {0, 0, 8, 8}, {}, mask, {8, 8}};
        e.set_region_selection(s);
        auto r = e.copy_selection();
        check(paint(*r).tiles.contains({0, 0}) == (state < 3),
              "forward mask Optimize prunes tint-zero fold backing while FullPlane/Rectangle retain it");
    }
}
void ordinary_and_live() {
    for (auto family : {0x11000800u, 0x11001000u})
        for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
            auto data = fixture(depth, depth, 8, 8, family);
            data.layers[0].planes[1].common.flags[1] = 0;
            auto& image = *data.layers[0].planes[0].raster;
            selection_detail::store_raw_pixel(image, 2, 2,
                                              depth == 64   ? 0x80ff123456789abcull
                                              : depth == 32 ? 0x80432110ull
                                              : depth == 24 ? 0x123456ull
                                              : depth == 16 ? 0x88ffull
                                              : depth == 8  ? 127
                                              : depth == 2  ? 3
                                                            : 1);
            Document d(data);
            d.set_region_selection(full_selection(8, 8));
            auto p = d.copy_selection();
            check(modal_detail::raster_same(paint(*p), image),
                  "ordinary PaintMono/Gray COPY covers seven depths when companion gate does not run");
        }
    auto data = fixture();
    data.layers[0].planes[0].raster->set_pixel(2, 2, Pixel::rgba8(255, 255, 255, 128));
    data.layers[0].planes[1].raster->set_pixel(2, 2, Pixel::rgba8(0, 0, 0, 128));
    FloatingSelection source;
    source.kind = FloatingKind::PaintMono;
    source.layers = std::make_shared<const std::vector<Layer>>(data.layers);
    source.capture_frame = source.tight_bounds = {1, 1, 4, 4};
    Document d(fixture());
    d.paste_foreign_floating(source, "live PaintMono");
    d.move_floating_selection(4, -3);
    const auto live = d.floating_selection();
    const auto generation = d.state_generation();
    auto p = d.copy_selection();
    check(p->layers->front().planes.size() == 2 && paint(*p).pixel(2, 2) == Pixel::rgba8(255, 255, 255, 128) &&
              p->layers->front().planes[1].raster->pixel(2, 2) == Pixel::rgba8(0, 0, 0, 128),
          "live PaintMono COPY clones all raw children and never applies CopyPaintAndLine fold");
    check(d.floating_selection() == live && d.state_generation() == generation &&
              p->capture_frame == live->capture_frame,
          "live clone preserves original floating identity/clocks and raw frame");
    d = Document(data);
    d.set_region_selection(full_selection(8, 8));
    auto exported = d.copy_selection();
    auto imported = prepare_plain_paste(fixture(), *exported);
    Document receiver(fixture());
    receiver.paste_foreign_floating(*imported.floating, "folded paste");
    receiver.finalize_floating_selection();
    check(receiver.data.layers.back().planes[0].raster->pixel(2, 2) == Pixel::rgba8(85, 85, 85, 192),
          "folded PaintMono COPY completes foreign import and real finalization");
}
void projected_low_fold() {
    auto data = fixture(8, 32);
    data.layers[0].planes[1].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 0));
    data.layers[0].planes[1].raster->set_pixel(1, 0, Pixel::rgba8(255, 255, 255));
    Document d(data);
    d.set_region_selection(rectangle_selection({-1, 0, 3, 1}));
    auto packet = d.copy_selection();
    check(selection_detail::raw_pixel(paint(*packet), 0, 0) == 255 &&
              selection_detail::raw_pixel(paint(*packet), 1, 0) == 0,
          "negative low-depth three-pass fold clips equal origins without shifting source cursor");
    auto high = fixture(32, 32);
    high.layers[0].planes[1].raster->set_pixel(0, 0, Pixel::rgba8(0, 0, 0));
    high.layers[0].planes[1].raster->set_pixel(1, 0, Pixel::rgba8(255, 255, 255));
    Document h(high);
    h.set_region_selection(rectangle_selection({-1, 0, 3, 1}));
    auto hp = h.copy_selection();
    check(!paint(*hp).pixel(0, 0).a && paint(*hp).pixel(1, 0) == Pixel::rgba8(0, 0, 0),
          "negative high-depth CommonCopy3 clamps destination without advancing source cursor");
}
void failures() {
    for (int kind = 0; kind < 4; ++kind) {
        auto data = fixture(kind == 0 ? 8 : 32);
        if (kind == 1) {
            data.layers[0].planes[0].common.resolution = 72;
            data.layers[0].planes[0].raster->resolution = 72;
        }
        if (kind == 2)
            data.layers[0].planes[1].raster->tiles[{0, 0}] = std::make_shared<Bytes>(2);
        Document d(data);
        d.set_region_selection(kind == 3 ? rectangle_selection({-1, 0, 4, 4}) : full_selection(8, 8));
        const auto before = d.data;
        const auto generation = d.state_generation();
        if (kind == 2)
            rejects([&] { d.copy_selection(); }, "malformed companion rejects whole command");
        else
            check(bool(d.copy_selection()), "low-primary/DPI/negative fold is admitted");
        check(modal_detail::data_same(d.data, before) && !d.can_undo(),
              "fold preparation preserves source and history");
    }
    auto data = fixture();
    data.layers[0].planes[0].raster->set_pixel(1, 1, Pixel::rgba8(255, 255, 255, 128));
    data.layers[0].planes[1].raster->set_pixel(1, 1, Pixel::rgba8(0, 0, 0, 128));
    Document d(data);
    d.set_region_selection(full_selection(8, 8));
    const auto before = d.data;
    const auto generation = d.state_generation();
    bool success{};
    int failures{};
    for (int n = 0; n < 180 && !success; ++n) {
        fail_after = n;
        try {
            auto p = d.copy_selection();
            fail_after = -1;
            success = bool(p);
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++failures;
            check(modal_detail::data_same(d.data, before) && d.state_generation() == generation && !d.can_undo(),
                  "actual allocation failures preserve both source planes and indication/history state");
        }
    }
    check(success && failures > 20, "allocator sweep exercises complete fold pipeline and succeeds");
    for (int stage : {2, 3}) {
        d = Document(data);
        d.set_region_selection(full_selection(8, 8));
        std::stop_source stop;
        hook_size = data.layers[0].planes[0].raster->tile_bytes();
        skip = stage;
        fired = false;
        cancelled = &stop;
        rejects([&] { d.copy_selection(stop.get_token()); },
                "actual fold COW or final deep-copy allocation observes cancellation");
        hook_size = 0;
        cancelled = nullptr;
        check(fired && modal_detail::data_same(d.data, before) && !d.can_undo(),
              "late folded COPY cancellation publishes no source or tail");
    }
    std::uint64_t bytes = modal_detail::max_bytes - data.layers[0].planes[0].raster->tile_bytes() - 96, work{};
    rejects(
        [&] {
            selection_copy_detail::raster_payload(data.layers[0], data.layers[0].planes[0], full_selection(8, 8),
                                                  {8, 8}, bytes, work, {}, &data.layers[0].planes[1]);
        },
        "fold COW and final independent copy share one storage ledger");
    bytes = 0;
    work = modal_detail::max_work - 1;
    rejects(
        [&] {
            selection_copy_detail::raster_payload(data.layers[0], data.layers[0].planes[0], full_selection(8, 8),
                                                  {8, 8}, bytes, work, {}, &data.layers[0].planes[1]);
        },
        "fold physical walk cannot bypass aggregate work limit");
    d = Document(data);
    d.set_region_selection(full_selection(8, 8));
    SelectionCopyOptions options;
    hook_size = data.layers[0].planes[0].raster->tile_bytes();
    skip = 0;
    fired = false;
    changed_options = &options;
    auto p = d.copy_selection(options, {});
    hook_size = 0;
    changed_options = nullptr;
    check(fired && options.copy_paint_and_line == 0 && paint(*p).pixel(1, 1) == Pixel::rgba8(85, 85, 85, 192),
          "explicit preference is captured by value before allocator delivery mutates the caller's options");
}
}  // namespace
void* operator new(std::size_t n) {
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (hook_size && n == hook_size) {
        if (skip > 0)
            --skip;
        else {
            hook_size = 0;
            fired = true;
            if (cancelled)
                cancelled->request_stop();
            if (changed_options)
                changed_options->copy_paint_and_line = 0;
        }
    }
    if (void* p = std::malloc(n ? n : 1))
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
        ordering();
        gates();
        physical();
        ordinary_and_live();
        projected_low_fold();
        failures();
        std::cout << checks << " PaintMono COPY checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        hook_size = 0;
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
