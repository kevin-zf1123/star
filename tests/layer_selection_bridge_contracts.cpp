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
std::size_t hook_size{};
std::stop_source* cancel{};
Document* replace_selection{};
Bytes* mutate_source{};
BinaryMask* mutate_selection{};
Document* change_runtime{};
int runtime_kind{};
std::shared_ptr<const AttachedTemporaryLayers> new_attached;
bool fired{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
bool same_selection(const RegionSelection& a, const RegionSelection& b) {
    auto left = a, right = b;
    left.mask.reset();
    right.mask.reset();
    if (left != right || bool(a.mask) != bool(b.mask))
        return false;
    if (!a.mask)
        return true;
    if (a.mask->width() != b.mask->width() || a.mask->height() != b.mask->height())
        return false;
    for (int y = 0; y < a.mask->height(); ++y)
        for (int x = 0; x < a.mask->width(); ++x)
            if (a.mask->test(x, y) != b.mask->test(x, y))
                return false;
    for (int y = 0; y < (a.mask->height() + 255) / 256; ++y)
        for (int x = 0; x < (a.mask->width() + 255) / 256; ++x)
            if (a.mask->block_present(x, y) != b.mask->block_present(x, y))
                return false;
    return true;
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
Document make(int pagew = 8, int pageh = 8, int sw = 8, int sh = 8) {
    auto data = make_document(pagew, pageh);
    LayerCreateOptions options;
    options.family = 0x10008000;
    auto l = make_layer(data.base, options);
    l.common.width = sw;
    l.common.height = sh;
    l.common.depth = 1;
    auto& p = l.planes[0];
    p.common.width = sw;
    p.common.height = sh;
    p.common.depth = 1;
    p.raster.emplace(sw, sh, 1, 288);
    p.common.resolution = 288;
    data.layers = {std::move(l)};
    data.current_layer = 0;
    return Document(std::move(data));
}
Raster& raster(Document& d) {
    return *d.data.layers[0].planes[0].raster;
}
void bit(Document& d, int x, int y) {
    auto& tile = raster(d).tiles[{x / 256, y / 256}];
    if (!tile)
        tile = std::make_shared<Bytes>(8192, 0);
    (*tile)[std::size_t(y % 256) * 32 + (x % 256) / 8] |= 0x80u >> (x % 8);
}
void geometry() {
    auto d = make();
    bit(d, 2, 1);
    d.data.layers[0].common.x = 4;
    d.data.layers[0].common.y = -2;
    auto previous = rectangle_selection({1, 1, 2, 2}, {7, 8}, {8, 8});
    previous.carrier_dpi = 72;
    d.set_region_selection(previous);
    const auto wire = encode_cel(d.data);
    check(d.layer_to_selection("from layer"), "current selection family admits inverse bridge");
    const auto& s = d.region_selection;
    check(s.state == SelectionLayerState::Mask && s.bounds == Rect{2, 1, 1, 1} &&
              s.origin == std::array<int, 2>{-252, -2} && s.carrier_size == std::array<int, 2>{264, 11} &&
              s.carrier_dpi == 72,
          "literal native expansion uses old live WH/DPI, not source DPI");
    check(s.mask && s.mask->test(2, 1) && !s.mask->test(258, 1) && s.contains_document(-250, -1) &&
              !s.contains_document(6, -1),
          "Copy1 uses unchanged extent coordinates, not AllocateRect padding");
    check(!d.modified() && encode_cel(d.data) == wire && d.can_undo(),
          "selection-only import preserves artwork and ordinary dirty");
    d.undo();
    check(d.region_selection.bounds == previous.bounds && d.region_selection.origin == previous.origin &&
              d.region_selection.carrier_size == std::array<int, 2>{8, 8} && d.region_selection.carrier_dpi == 72 &&
              !d.can_undo(),
          "one Undo restores old selection and carrier");
    d.redo();
    check(d.region_selection.bounds == Rect{2, 1, 1, 1} &&
              d.region_selection.carrier_size == std::array<int, 2>{264, 11} && d.region_selection.mask->test(2, 1),
          "one Redo restores prepared imported bits");
    for (const auto& c : std::array<std::array<int, 6>, 2>{{{-4, 0, 13, 8, -4, 0}, {20, 20, 17, 17, 20, 20}}}) {
        auto q = make();
        q.data.layers[0].common.x = c[0];
        q.data.layers[0].common.y = c[1];
        q.layer_to_selection("empty positioning");
        check(q.region_selection.carrier_size == std::array<int, 2>{c[2], c[3]} &&
                  q.region_selection.origin == std::array<int, 2>{c[4], c[5]} &&
                  q.region_selection.state == SelectionLayerState::Cleared,
              "independent negative/disjoint native gap controls");
    }
    d = make(8, 8, 1024, 8);
    bit(d, 900, 0);
    check(d.layer_to_selection("clipped source") && d.region_selection.state == SelectionLayerState::Mask &&
              d.region_selection.bounds == Rect{900, 0, 1, 1} &&
              d.region_selection.carrier_size == std::array<int, 2>{8, 8} &&
              d.region_selection.mask->extent({0, 0, 8, 8}) == Rect{},
          "nonempty source extent remains state3 even when all writes clip outside live carrier");
    d = make();
    d.data.layers[0].common.x = 4;
    d.data.layers[0].common.y = -2;
    raster(d).tiles[{0, 0}] = std::make_shared<Bytes>(8192, 0);
    d.set_region_selection(rectangle_selection({1, 1, 1, 1}, {}, {8, 8}));
    check(d.layer_to_selection("empty") && d.region_selection.state == SelectionLayerState::Cleared &&
              !d.region_selection.mask && d.region_selection.bounds == Rect{256, 0, 0, 0} &&
              d.region_selection.origin == std::array<int, 2>{-252, -2} && raster(d).tiles.size() == 1,
          "empty source preserves source zero block and first-run expanded clear header");
    d.undo();
    d.redo();
    check(d.region_selection.state == SelectionLayerState::Cleared && d.region_selection.bounds == Rect{} &&
              d.region_selection.origin == std::array<int, 2>{} &&
              d.region_selection.carrier_size == std::array<int, 2>{8, 8},
          "state0 history intentionally discards bounds/origin while retaining the carrier made live by Undo");
}
void physical() {
    for (bool zero_middle : {false, true}) {
        auto d = make(768, 512, 768, 512);
        bit(d, 1, 0);
        bit(d, 513, 255);
        if (zero_middle)
            raster(d).tiles[{1, 0}] = std::make_shared<Bytes>(8192, 0);
        raster(d).tiles[{1, 1}] = std::make_shared<Bytes>(8192, 0);
        d.set_region_selection(cleared_selection({}, {768, 512}));
        d.layer_to_selection("physical Copy1");
        const auto& s = d.region_selection;
        const auto& m = *s.mask;
        check(s.bounds == Rect{1, 0, 513, 256} && s.carrier_size == std::array<int, 2>{768, 512},
              "source tight extent comes from selected bits, not backing or owner dimensions");
        check(m.test(1, 0) && m.test(513, 255) && m.block_present(0, 0) && m.block_present(0, 1) &&
                  m.block_present(2, 0) && m.block_present(2, 1),
              "partial-width Copy1 retains extra terminal cursor blocks");
        check(m.block_present(1, 0) == zero_middle && !m.block_present(1, 1),
              "full-width missing block stays absent; present-zero is copied; outside-extent zero block is ignored");
        for (int y = 256; y < 512; ++y)
            for (int x : {1, 513})
                check(!m.test(x, y), "terminal cursor blocks contain zero bits");
        auto tile = raster(d).tiles.at({0, 0});
        (*tile)[0] = 0;
        check(m.test(1, 0), "runtime mask does not alias raster tile bytes");
    }
    auto d = make(257, 257, 257, 257);
    bit(d, 0, 0);
    bit(d, 256, 256);
    raster(d).tiles[{1, 0}] = std::make_shared<Bytes>(8192, 0);
    d.layer_to_selection("full CopyAll shortcut");
    check(d.region_selection.mask->block_present(1, 0) && !d.region_selection.mask->block_present(0, 1) &&
              d.region_selection.mask->test(256, 256),
          "exact full-size Copy1 shortcut preserves source presence without extra terminal blocks");
}
void gates() {
    auto d = make();
    bit(d, 2, 2);
    d.data.layers[0].common.flags = {1, 0, 0, 1, 0};
    d.data.layers[0].common.runtime_operable = false;
    d.data.layers[0].common.opacity = 0;
    d.data.layers[0].common.opacity_mode = 99;
    d.data.layers[0].current_plane = -1;
    d.data.layers[0].planes[0].common.flags = {1, 0, 0, 1, 0};
    d.data.layers[0].planes[0].common.x = 999;
    d.data.layers[0].planes[0].common.y = -999;
    check(d.layer_to_selection("gate") && d.region_selection.mask->test(2, 2),
          "current root gate ignores visible/selected/lock/style, current-plane index and childXY");
    for (int which : {0, 1}) {
        d = make();
        if (which == 0)
            d.data.current_layer = -1;
        else
            d.data.layers[0].family = 0x10000100;
        check(!d.layer_to_selection("no source") && !d.can_undo() && !d.modified(),
              "missing/wrong current root rejects without history");
    }
    for (int which : {0, 1, 2, 3, 4, 5}) {
        d = make();
        bit(d, 2, 2);
        if (which == 0)
            d.data.layers[0].planes.clear();
        if (which == 1)
            d.data.layers[0].planes[0].family = 0x10000002;
        if (which == 2)
            raster(d).tiles[{0, 0}].reset();
        if (which == 3)
            raster(d).tiles[{1, 0}] = std::make_shared<Bytes>(8192, 0);
        if (which == 4)
            (*raster(d).tiles.at({0, 0}))[8191] = 1;
        if (which == 5)
            d.region_selection.carrier_dpi = std::numeric_limits<double>::infinity();
        const auto s = d.region_selection;
        rejects([&] { d.layer_to_selection("invalid"); }, "unrepresentable source/carrier rejects");
        check(d.region_selection == s && !d.can_undo(),
              "source admission failure leaves selection/history unpublished");
    }
}
void failures() {
    auto d = make();
    bit(d, 2, 2);
    d.set_region_selection(rectangle_selection({1, 1, 1, 1}));
    const auto before = d.region_selection;
    const auto wire = encode_cel(d.data);
    std::stop_source early;
    early.request_stop();
    rejects([&] { d.layer_to_selection("stop", early.get_token()); }, "pre-cancelled import rejects");
    for (long n : {0, 1, 2, 4, 8}) {
        fail_after = n;
        bool failed{};
        try {
            d.layer_to_selection("allocation");
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        fail_after = -1;
        check(failed && d.region_selection == before && !d.can_undo() && encode_cel(d.data) == wire,
              "allocation failure preserves source and history");
    }
    const std::string label(1023, 'x');
    std::stop_source late;
    hook_size = 1024;
    cancel = &late;
    fired = false;
    rejects([&] { d.layer_to_selection(label, late.get_token()); },
            "stop during final history-label allocation prevents publication");
    hook_size = 0;
    cancel = nullptr;
    check(fired && late.stop_requested() && d.region_selection == before && !d.can_undo(),
          "real late allocation stop fired with no history");
    hook_size = 1024;
    replace_selection = &d;
    fired = false;
    rejects([&] { d.layer_to_selection(label); }, "newer delivered selection rejects stale candidate");
    hook_size = 0;
    replace_selection = nullptr;
    check(fired && d.region_selection.bounds == Rect{5, 5, 1, 1} && !d.can_undo(),
          "newer selection survives final-window rejection");
    hook_size = 1024;
    mutate_source = raster(d).tiles.at({0, 0}).get();
    fired = false;
    rejects([&] { d.layer_to_selection(label); }, "mutable raster alias modification rejects stale candidate");
    hook_size = 0;
    mutate_source = nullptr;
    check(fired && (*raster(d).tiles.at({0, 0}))[0] == 0x80 && !d.can_undo(),
          "new source bytes survive stale rejection");
    auto mask = std::make_shared<BinaryMask>(8, 8);
    mask->set(1, 1);
    d.set_region_selection({SelectionLayerState::Mask, {1, 1, 1, 1}, {}, mask, {8, 8}});
    hook_size = 1024;
    mutate_selection = mask.get();
    fired = false;
    rejects([&] { d.layer_to_selection(label); }, "old selection mask alias mutation rejects stale history");
    hook_size = 0;
    mutate_selection = nullptr;
    check(fired && mask->test(6, 6) && !d.can_undo(), "new mask mutation survives rejected import");
    for (int kind : {0, 1, 2, 3}) {
        d = make();
        bit(d, 2, 2);
        new_attached = std::make_shared<const AttachedTemporaryLayers>();
        hook_size = 1024;
        change_runtime = &d;
        runtime_kind = kind;
        fired = false;
        rejects([&] { d.layer_to_selection(label); },
                "new shared support runtime rejects stale whole-document publication");
        hook_size = 0;
        change_runtime = nullptr;
        check(fired && !d.can_undo() &&
                  (kind == 0   ? d.attached_temporary_layers() == new_attached
                   : kind == 1 ? d.grid.origin[0] == 77
                   : kind == 2 ? d.guide.origin[1] == 88
                               : d.path == std::filesystem::path("newer-path.cel")),
              "new attached/grid/guide/path state survives stale import rejection");
    }
    auto large = make(8, 8, 25600, 1792);
    auto zero = std::make_shared<Bytes>(8192, 0);
    for (int y = 0; y < 7; ++y)
        for (int x = 0; x < 100; ++x)
            raster(large).tiles[{x, y}] = zero;
    large.set_region_selection(rectangle_selection({1, 1, 3, 3}));
    check(large.layer_to_selection("empty bit plane") && !large.region_selection.active() && large.can_undo(),
          "an empty mask imported from aliased storage clears the live selection");
    check(raster(large).tiles.size() == 700 &&
              std::ranges::all_of(raster(large).tiles,
                                  [&](const auto& tile) { return tile.second && *tile.second == *zero; }),
          "selection import preserves every byte of the aliased source blocks");
    large.undo();
    check(large.region_selection.bounds == Rect{1, 1, 3, 3}, "undo restores the prior selection");
    d = make();
    bit(d, 2, 2);
    d.layer_to_selection("redo");
    d.undo();
    check(d.can_redo(), "selection import creates redo branch");
    rejects([&] { d.layer_to_selection("cancel", early.get_token()); }, "cancel preserves redo");
    check(d.can_redo() && !d.can_undo(), "failed import never truncates redo");
}
void floating() {
    auto data = make_document(8, 8);
    data.layers[0].common.flags[2] = data.layers[0].planes[0].common.flags[2] = 1;
    data.layers[0].planes[0].raster->set_pixel(1, 1, Pixel::rgba8(240, 10, 20));
    Document d(std::move(data));
    d.set_region_selection(full_selection(8, 8));
    d.begin_floating_selection_move("capture");
    d.move_floating_selection(2, 1);
    const auto floating = d.floating_selection();
    auto old = d.region_selection;
    old.carrier_dpi = selection_carrier_dpi(old, d.data.base.dpi);
    LayerCreateOptions options;
    options.family = 0x10008000;
    auto source = make_layer(d.data.base, options);
    source.planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(8192, 0);
    (*source.planes[0].raster->tiles.at({0, 0}))[0] = 0x20;
    d.data.layers.push_back(std::move(source));
    d.data.current_layer = 1;
    const auto source_id = d.data.layers[1].common.runtime_identity;
    check(d.layer_to_selection("settle and import") && !d.has_floating_selection() &&
              d.region_selection.bounds == Rect{2, 0, 1, 1} &&
              d.data.layers[0].planes[0].raster->pixel(3, 2) == Pixel::rgba8(240, 10, 20) &&
              d.data.layers[1].common.runtime_identity == source_id,
          "settle live floating first and import originally bound selection layer");
    d.undo();
    check(d.floating_selection() && d.floating_selection()->delta == floating->delta &&
              d.floating_selection()->kind == floating->kind && d.floating_selection()->sources && floating->sources &&
              d.floating_selection()->sources->size() == floating->sources->size() &&
              d.floating_selection()->sources->front().layer == floating->sources->front().layer &&
              d.floating_selection()->sources->front().planes == floating->sources->front().planes &&
              d.floating_selection()->layers->size() == floating->layers->size() &&
              same_selection(d.region_selection, old) && d.data.layers[0].planes[0].raster->pixel(3, 2).a == 0,
          "one Undo restores prior floating/selection and settlement artwork");
    d.redo();
    check(!d.has_floating_selection() && d.region_selection.bounds == Rect{2, 0, 1, 1} &&
              d.data.layers[0].planes[0].raster->pixel(3, 2) == Pixel::rgba8(240, 10, 20),
          "one Redo reapplies settlement and imported selection");
    auto own = make();
    bit(own, 2, 2);
    own.data.layers[0].common.flags[2] = own.data.layers[0].planes[0].common.flags[2] = 1;
    own.set_region_selection(full_selection(8, 8));
    own.begin_floating_selection_move("selection layer capture");
    own.move_floating_selection(2, 1);
    check(own.has_floating_selection(), "canonical binary selection artwork can be captured as live floating");
    check(own.layer_to_selection("read settled source") && own.region_selection.bounds == Rect{4, 3, 1, 1} &&
              own.region_selection.mask->test(4, 3) && !own.region_selection.mask->test(2, 2),
          "bound source bitmap is read after floating settlement rather than before");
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
        hook_size = 0;
        fired = true;
        if (cancel)
            cancel->request_stop();
        if (replace_selection)
            replace_selection->set_region_selection(rectangle_selection({5, 5, 1, 1}));
        if (mutate_source)
            (*mutate_source)[0] = 0x80;
        if (mutate_selection)
            mutate_selection->set(6, 6);
        if (change_runtime) {
            if (runtime_kind == 0)
                change_runtime->publish_attached_temporary_layers(new_attached);
            if (runtime_kind == 1)
                change_runtime->grid.origin[0] = 77;
            if (runtime_kind == 2)
                change_runtime->guide.origin[1] = 88;
            if (runtime_kind == 3)
                change_runtime->path = "newer-path.cel";
        }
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
        geometry();
        physical();
        gates();
        failures();
        floating();
        std::cout << checks << " layer selection bridge checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        hook_size = 0;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
