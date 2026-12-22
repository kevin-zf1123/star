#include "retas/filters.hpp"
#include "retas/fill.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
namespace hooks {
long fail = -1, stop = -1, action_at = -1, count{};
bool counting{};
std::stop_source* cancellation{};
void (*action)(void*){};
void* context{};
void visit() {
    if (counting)
        ++count;
    if (action && action_at-- == 0) {
        const auto fn = action;
        action = nullptr;
        fn(context);
    }
    if (cancellation && stop-- == 0) {
        auto* token = cancellation;
        cancellation = nullptr;
        token->request_stop();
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
using selection_detail::raw_pixel;
using selection_detail::store_raw_pixel;
namespace {
int checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
DustSettings settings() {
    DustSettings s;
    s.use_millimeters = false;
    s.size_px = 1;
    return s;
}
std::uint64_t ink(int depth) {
    return depth == 1    ? 1
           : depth == 2  ? 3
           : depth == 8  ? 200
           : depth == 16 ? 0x7f01
           : depth == 24 ? 0
           : depth == 32 ? 0xff123456ull
                         : 0xffff123456789abcull;
}
DocumentData source(int depth = 8, int width = 7, int height = 7) {
    auto d = make_document(width, height, depth, 100);
    d.layers[0].common.flags[2] = 1;
    d.active_plane()->common.flags[2] = 1;
    d.active_plane()->pixels_changed = false;
    if (depth == 24)
        d.active_plane()->common.opacity_mode = 5;
    return d;
}
Plane plane(int width, int height, int depth = 8, double dpi = 100) {
    auto p = source(depth, width, height).layers[0].planes[0];
    p.common.resolution = dpi;
    p.raster->resolution = dpi;
    return p;
}
Document fresh() {
    auto d = source();
    store_raw_pixel(*d.active_plane()->raster, 3, 3, 200);
    return Document(std::move(d));
}
void query_and_driver() {
    auto data = source();
    check(can_apply_dust_filter(data), "marked visible operable child admits ordinary Dust");
    data.layers[0].common.flags[2] = 0;
    data.layers[0].common.runtime_operable = false;
    data.layers[0].common.flags[0] = 1;
    check(can_apply_dust_filter(data), "query leaves owner mark operability and busy to execution");
    Document d(data);
    const auto skipped = d.apply_dust_filter(settings());
    check(skipped.status == DustFilterStatus::Skipped && d.modified() && !d.can_undo() &&
              d.data.active_plane()->raster_modified,
          "skipped owner retains all-child prebinding dirtiness without new history");
    data.layers[0].common.flags[1] = 0;
    check(!can_apply_dust_filter(data), "query rejects hidden owner");
    for (auto family : {0x10000100u, 0x10000400u, 0x11000800u, 0x11001000u, 0x18004000u}) {
        data = source();
        data.layers[0].family = family;
        data.active_plane()->common.opacity_mode = 4;
        check(!can_apply_dust_filter(data), "all five primary query families reject active mode4");
    }
    for (auto family : {0x10008000u, 0x12000200u, 0x14002000u}) {
        data = source();
        data.layers[0].family = family;
        data.active_plane()->common.opacity_mode = 4;
        data.active_plane()->common.flags[2] = 0;
        store_raw_pixel(*data.active_plane()->raster, 3, 3, 200);
        auto other = plane(7, 7);
        store_raw_pixel(*other.raster, 3, 3, 200);
        data.layers[0].planes.push_back(other);
        check(can_apply_dust_filter(data),
              "secondary query allows unmarked mode4 current when another child admits it");
        d = Document(data);
        const auto result = d.apply_dust_filter(settings());
        check(result.applied() && result.changed_pixels == 1 &&
                  raw_pixel(*d.data.layers[0].planes[1].raster, 3, 3) == 200,
              "mode4 driver executes only visible current even when unmarked");
    }
    data = source();
    store_raw_pixel(*data.active_plane()->raster, 3, 3, 200);
    data.active_plane()->common.runtime_operable = false;
    data.active_plane()->common.flags[0] = 1;
    auto other = plane(7, 7);
    store_raw_pixel(*other.raster, 3, 3, 200);
    data.layers[0].planes.push_back(other);
    d = Document(data);
    check(d.apply_dust_filter(settings()).changed_pixels == 2,
          "execution includes marked visible busy and nonoperable children after query admission");
    data = source();
    store_raw_pixel(*data.active_plane()->raster, 3, 3, 200);
    other = plane(7, 7);
    other.common.flags[1] = 0;
    store_raw_pixel(*other.raster, 3, 3, 200);
    data.layers[0].planes.push_back(other);
    other = plane(7, 7);
    other.common.flags[2] = 0;
    store_raw_pixel(*other.raster, 3, 3, 200);
    data.layers[0].planes.push_back(other);
    d = Document(data);
    check(d.apply_dust_filter(settings()).changed_pixels == 1 && d.data.layers[0].planes[1].raster_modified &&
              d.data.layers[0].planes[2].raster_modified,
          "hidden and unmarked siblings bind and become dirty without executing");
    check(raw_pixel(*d.data.layers[0].planes[1].raster, 3, 3) == 200 &&
              raw_pixel(*d.data.layers[0].planes[2].raster, 3, 3) == 200,
          "unexecuted siblings retain their content");
    data.layers[0].planes[2].opaque = true;
    data.layers[0].planes[2].raster.reset();
    d = Document(data);
    const auto before = encode_cel(d.data);
    const auto g = d.state_generation();
    check(d.apply_dust_filter(settings()).rejected() && encode_cel(d.data) == before && !d.modified() &&
              !d.can_undo() && d.state_generation() == g,
          "unsafe hidden or unmarked bound child rejects before any live publication");
}
void seven_depth_history() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Document blank(source(depth));
        const auto result = blank.apply_dust_filter(settings());
        check(
            result.applied() && result.changed_pixels == 0 && !result.storage_changed && blank.can_undo() &&
                blank.modified() && blank.data.active_plane()->raster->tiles.empty(),
            "seven-depth all-missing normal worker success records native history and dirtiness without inventing backing");
        blank.undo();
        check(!blank.can_undo() && blank.can_redo() && blank.modified(),
              "native Undo keeps the bound raster dirty even with no content differences");
        blank.redo();
        auto data = source(depth);
        store_raw_pixel(*data.active_plane()->raster, 3, 3, ink(depth));
        Document d(data);
        const auto r = d.apply_dust_filter(settings());
        check(r.applied() && r.changed_pixels == 1 && d.can_undo() &&
                  raw_pixel(*d.data.active_plane()->raster, 3, 3) == selection_detail::clear_word(depth),
              "ordinary typed history executes every canonical depth");
        d.mark_saved({}, std::make_shared<const Bytes>(encode_cel(d.data)));
        check(!d.modified(), "Save clears ordinary native dirty latch");
        d.undo();
        check(d.modified() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == ink(depth),
              "Undo after Save restores source and latches native dirtiness");
        d.redo();
        check(d.modified(), "Redo back to saved pixels remains natively dirty");
    }
    auto d = fresh();
    d.region_selection = rectangle_selection({2, 2, 3, 3});
    d.apply_dust_filter(settings());
    store_raw_pixel(*d.data.active_plane()->raster, 0, 0, 77);
    d.set_region_selection(rectangle_selection({0, 0, 1, 1}));
    const auto selected = d.region_selection;
    const auto sg = d.region_selection_generation();
    d.data.active_plane()->common.flags[1] = 0;
    d.data.active_plane()->common.flags[2] = 0;
    d.undo();
    check(raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200 &&
              raw_pixel(*d.data.active_plane()->raster, 0, 0) == 77 && d.region_selection == selected &&
              d.region_selection_generation() == sg && !d.data.active_plane()->common.flags[1] &&
              !d.data.active_plane()->common.flags[2],
          "typed ROI replay preserves outside pixels and later selection visibility and marks");
}
Document failure_source(bool small_first = false) {
    auto data = source(8, 32, 32);
    data.layers[0].planes[0] = plane(small_first ? 8 : 32, small_first ? 8 : 32);
    auto second = plane(small_first ? 32 : 8, small_first ? 32 : 8);
    if (small_first) {
        data.layers[0].planes[0].common.flags[2] = 0;
        store_raw_pixel(*second.raster, 15, 15, 200);
    } else
        store_raw_pixel(*data.layers[0].planes[0].raster, 15, 15, 200);
    data.layers[0].planes.push_back(second);
    Document d(data);
    d.region_selection = rectangle_selection({10, 10, 10, 10}, {}, {32, 32});
    return d;
}
void normal_failure_and_empty_history() {
    auto d = failure_source();
    auto third = plane(32, 32);
    store_raw_pixel(*third.raster, 15, 15, 200);
    d.data.layers[0].planes.push_back(third);
    d.transact("first", [](DocumentData& data) { data.layers[0].common.name = {1}; });
    d.transact("future", [](DocumentData& data) { data.layers[0].common.name = {2}; });
    d.undo();
    const auto g = d.state_generation();
    const auto failed = d.apply_dust_filter(settings());
    check(failed.status == DustFilterStatus::WorkerFailed && failed.changed_pixels == 1 && d.can_undo() &&
              d.can_redo() && d.state_generation() == g + 1,
          "normal worker false publishes completed writes while retaining both history directions");
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 15, 15) == 0 &&
              raw_pixel(*d.data.layers[0].planes[2].raster, 15, 15) == 200,
          "failed child stops later execution without rolling back the earlier worker");
    for (const auto& p : d.data.layers[0].planes)
        check(p.raster_modified, "prebinding dirtiness includes empty-ROI failed and unexecuted later children");
    d.redo();
    check(d.data.layers[0].common.name == Bytes{2}, "normal-failure publication retains the original redo branch");
    d = failure_source(true);
    const auto empty = d.apply_dust_filter(settings());
    check(
        empty.applied() && empty.changed_pixels == 1 && d.can_undo() && !d.modified() &&
            !d.data.layers[0].planes[1].raster_modified && raw_pixel(*d.data.layers[0].planes[1].raster, 15, 15) == 0,
        "empty first-child bind still records an empty history item after a later worker writes and can remain clean");
    d.undo();
    check(!d.modified() && raw_pixel(*d.data.layers[0].planes[1].raster, 15, 15) == 0 && d.can_redo(),
          "empty native item Undo retains the unbound write and clean state");
    d.redo();
    check(!d.modified(), "empty item Redo does not manufacture dirtiness");
    d.transact("generic", [](DocumentData& data) { data.layers[0].common.name = {9}; });
    d.mark_saved({}, std::make_shared<const Bytes>(encode_cel(d.data)));
    d.undo();
    d.undo();
    d.redo();
    d.redo();
    check(!d.modified() && d.data.layers[0].common.name == Bytes{9},
          "empty native and generic history tokens interleave across Save and two-direction replay");
    d.undo();
    const auto skipped_generation = d.state_generation();
    d.data.layers[0].common.flags[2] = 0;
    const auto skipped = d.apply_dust_filter(settings());
    check(skipped.status == DustFilterStatus::Skipped && d.can_redo() && d.state_generation() == skipped_generation + 1,
          "skipped no-bind operation retains generic redo and advances currency generation");
    d.transact("branch", [](DocumentData& data) { data.layers[0].common.name = {7}; });
    d.undo();
    d.redo();
    check(!d.can_redo() && d.data.layers[0].common.name == Bytes{7},
          "generic branching retains its own monotonic content tokens after native history");
}
void mixed_dpi() {
    auto data = source(8, 32, 32);
    data.layers[0].planes[0] = plane(64, 64, 8, 200);
    data.layers[0].planes[0].common.flags[2] = 0;
    auto p = plane(32, 32, 8, 50);
    store_raw_pixel(*p.raster, 3, 4, 200);
    data.layers[0].planes.push_back(p);
    Document d(data);
    d.region_selection = rectangle_selection({5, 6, 4, 5}, {}, {32, 32});
    check(d.apply_dust_filter(settings()).applied(),
          "ordinary selected mixed-DPI workers execute without document-DPI admission");
    store_raw_pixel(*d.data.layers[0].planes[1].raster, 12, 14, 199);
    store_raw_pixel(*d.data.layers[0].planes[1].raster, 3, 4, 201);
    std::swap(d.data.layers[0].planes[0], d.data.layers[0].planes[1]);
    d.undo();
    check(
        raw_pixel(*d.data.layers[0].planes[0].raster, 12, 14) == 0 &&
            raw_pixel(*d.data.layers[0].planes[0].raster, 3, 4) == 201,
        "history uses the first child scaled ROI for every child and resolves reordered identities, independently of each worker ROI");
    d.redo();
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 12, 14) == 199 &&
              raw_pixel(*d.data.layers[0].planes[0].raster, 3, 4) == 201,
          "lazy opposite captures the same common history window");
    for (double carrier_dpi : {50., 100., 400.}) {
        data = source(8, 9, 9);
        data.base.dpi = 300;
        data.layers[0].planes[0] = plane(17, 17, 8, 200);
        store_raw_pixel(*data.active_plane()->raster, 5, 5, 200);
        d = Document(data);
        d.region_selection = {
            SelectionLayerState::Mask, {0, 0, 8, 8}, {}, std::make_shared<const BinaryMask>(9, 9), {9, 9}};
        d.region_selection.carrier_dpi = carrier_dpi;
        const auto r = d.apply_dust_filter(settings());
        check(
            r.applied() && raw_pixel(*d.data.active_plane()->raster, 5, 5) == (carrier_dpi == 100 ? 200u : 0u),
            "cleanup request owner/plane ratio is independent of the physical carrier cell ratio and explicit carrier DPI ignores document base DPI");
    }
    data = source(8, 9, 9);
    store_raw_pixel(*data.active_plane()->raster, 3, 3, 200);
    d = Document(data);
    d.region_selection = cleared_selection({20, 20}, {9, 9});
    check(d.apply_dust_filter(settings()).status == DustFilterStatus::WorkerFailed &&
              raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200 && d.modified() && !d.can_undo(),
          "state0 uses the retained physical carrier origin and rectangle while binding full child pages");
}
void failures() {
    auto base = fresh();
    const auto encoded = encode_cel(base.data);
    const auto g = base.state_generation();
    long allocations{};
    int failed{};
    {
        auto d = base;
        hooks::count = 0;
        hooks::counting = true;
        const auto result = d.apply_dust_filter(settings());
        hooks::counting = false;
        allocations = hooks::count;
        check(result.applied(), "allocation witness completes the real ordinary transaction");
    }
    for (long i = 0; i <= allocations; ++i) {
        auto d = base;
        hooks::fail = i;
        const auto r = d.apply_dust_filter(settings());
        hooks::fail = -1;
        if (r.applied())
            break;
        ++failed;
        check(r.rejected() && encode_cel(d.data) == encoded && !d.modified() && !d.can_undo() &&
                  !d.data.active_plane()->pixels_changed && d.state_generation() == g,
              "allocation failure preserves content dirty state history and generation at every preparation boundary");
    }
    check(failed > 20, "failure sweep reaches history preparation beyond execution");
    for (long i : {0L, allocations / 2, allocations - 1}) {
        auto d = base;
        std::stop_source stop;
        hooks::stop = i;
        hooks::cancellation = &stop;
        const auto r = d.apply_dust_filter(settings(), stop.get_token());
        hooks::cancellation = nullptr;
        check(r.cancelled() && encode_cel(d.data) == encoded && !d.modified() && !d.can_undo() &&
                  d.state_generation() == g,
              "early middle and final allocation stop never publishes partial candidates");
    }
    for (int mode = 0; mode < 3; ++mode) {
        auto d = fresh();
        hooks::context = &d;
        hooks::action_at = allocations - 1;
        hooks::action=mode==0?+[](void* p){auto& d=*static_cast<Document*>(p);d.set_region_selection(d.region_selection);}:mode==1?+[](void* p){static_cast<Document*>(p)->transact("newer",[](DocumentData& data){data.active_plane()->common.name={9};});}:+[](void* p){auto& d=*static_cast<Document*>(p);(*d.data.active_plane()->raster->tiles.at({0,0}))[0]=19;};
        const auto r = d.apply_dust_filter(settings());
        hooks::action = nullptr;
        check(r.rejected() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
              "late selection history or raw source reentry rejects the old candidate");
        if (mode == 0)
            check(d.region_selection_generation() == 1 && !d.can_undo(),
                  "same-valued selection reentry retains its new generation");
        if (mode == 1)
            check(d.can_undo() && d.data.active_plane()->common.name == Bytes{9},
                  "newer generic history survives stale native publication");
        if (mode == 2)
            check(raw_pixel(*d.data.active_plane()->raster, 0, 0) == 19 && !d.can_undo(),
                  "deep source comparison retains an untracked in-place backing mutation");
    }
    Document capped(source());
    capped.set_history_limit(100);
    for (int i = 0; i < 100; ++i)
        check(capped.apply_dust_filter(settings()).applied(),
              "native history reaches bounded capacity with identical content tokens");
    auto counted = capped;
    hooks::count = 0;
    hooks::counting = true;
    counted.apply_dust_filter(settings());
    hooks::counting = false;
    const auto cap_allocations = hooks::count;
    const auto cap_generation = capped.state_generation();
    hooks::context = &capped;
    hooks::action_at = cap_allocations - 1;
    hooks::action = +[](void* p) { static_cast<Document*>(p)->apply_dust_filter(settings()); };
    const auto stale = capped.apply_dust_filter(settings());
    hooks::action = nullptr;
    check(stale.rejected() && capped.state_generation() == cap_generation + 1,
          "generation rejects reentry even when capped history sizes and repeated top content tokens are unchanged");
    int count{};
    while (capped.can_undo()) {
        capped.undo();
        ++count;
    }
    check(count == 100, "reentrant native operation retains exactly the bounded history capacity");
    auto d = base;
    d.begin_text_preview(123);
    check(d.apply_dust_filter(settings()).rejected() && encode_cel(d.data) == encoded,
          "competing text preview rejects before binding");
    d.end_text_preview(123);
    d.set_region_selection(rectangle_selection({2, 2, 3, 3}));
    d.begin_floating_selection_move("capture");
    const auto fg = d.floating_selection_generation();
    check(d.apply_dust_filter(settings()).rejected() && d.floating_selection_generation() == fg,
          "unsettled floating content retains its ownership");
}
void failed_tail_and_limits() {
    auto base = failure_source();
    const auto before = encode_cel(base.data);
    const auto generation = base.state_generation();
    long allocations{};
    int failed{};
    {
        auto d = base;
        hooks::count = 0;
        hooks::counting = true;
        const auto r = d.apply_dust_filter(settings());
        hooks::counting = false;
        allocations = hooks::count;
        check(r.status == DustFilterStatus::WorkerFailed,
              "normal-failure allocation witness reaches the publishable false tail");
    }
    for (long i = 0; i <= allocations; ++i) {
        auto d = base;
        hooks::fail = i;
        const auto r = d.apply_dust_filter(settings());
        hooks::fail = -1;
        if (r.status == DustFilterStatus::WorkerFailed)
            break;
        ++failed;
        check(
            r.rejected() && encode_cel(d.data) == before && !d.modified() && !d.can_undo() &&
                d.state_generation() == generation,
            "allocation refusal remains atomic even after an earlier worker wrote and the driver reached normal failure");
    }
    check(failed > 20, "false-tail allocation sweep includes snapshots after the completed worker");
    for (long i : {allocations / 2, allocations - 1}) {
        auto d = base;
        std::stop_source stop;
        hooks::stop = i;
        hooks::cancellation = &stop;
        const auto r = d.apply_dust_filter(settings(), stop.get_token());
        hooks::cancellation = nullptr;
        check(r.cancelled() && encode_cel(d.data) == before && !d.modified() && d.state_generation() == generation,
              "stop during false-tail preparation discards completed candidate writes");
    }
    auto d = fresh();
    d.data.layers[0].planes.push_back(plane(8192, 8192));
    d.data.layers[0].planes.push_back(plane(8192, 8192));
    check(d.apply_dust_filter(settings()).applied() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == 0 &&
              d.can_undo(),
          "large sparse siblings share an ordinary edit without discarding the first worker");
    d.undo();
    check(raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
          "Undo preserves first plane in a large multi-plane edit");
    d = fresh();
    d.region_selection = {
        SelectionLayerState::Mask, {0, 0, 7, 7}, {}, std::make_shared<const BinaryMask>(16384, 16384), {16384, 16384}};
    const auto empty = d.apply_dust_filter(settings());
    check(!empty.rejected() && !empty.changed_pixels && raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
          "a large empty physical selection protects the source pixel");
    d = fresh();
    d.data.layers[0].common.x = INT32_MIN;
    d.region_selection.origin[0] = INT32_MAX;
    check(d.apply_dust_filter(settings()).rejected() && !d.modified() && !d.can_undo() &&
              raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
          "mapped-coordinate overflow discards private prebinding dirtiness");
}
}  // namespace
int main() {
    try {
        query_and_driver();
        seven_depth_history();
        normal_failure_and_empty_history();
        mixed_dpi();
        failures();
        failed_tail_and_limits();
        std::cout << checks << " ordinary Dust Document checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        hooks::fail = -1;
        hooks::action = nullptr;
        hooks::cancellation = nullptr;
        hooks::counting = false;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
