#include "retas/filter_tools.hpp"
#include "../src/document/raster_history.hpp"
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
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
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
DocumentData source(int depth = 32, int width = 7, int height = 7) {
    auto d = make_document(width, height, depth, 100);
    d.active_plane()->common.flags[2] = 1;
    d.active_plane()->pixels_changed = false;
    if (depth == 24)
        d.active_plane()->common.opacity_mode = 5;
    return d;
}
Document fresh(int depth = 32) {
    auto d = source(depth);
    store_raw_pixel(*d.active_plane()->raster, 3, 3, ink(depth));
    return Document(std::move(d));
}
FilterToolSettings settings(int type = 0, int size = 1) {
    auto s = default_filter_tool_settings(FilterToolKind::Dust);
    s.dust_type = type;
    s.size_px = size;
    return s;
}
FillResult run(Document& d, int type = 0, int size = 1, Rect roi = {2, 2, 3, 3}) {
    return d.apply_dust_tool(settings(type, size), false, roi);
}
void copy_literals() {
    for (int depth : {1, 2}) {
        Raster src(8, 4, depth, 100), dst(8, 4, depth, 100);
        store_raw_pixel(src, 0, 0, 0);
        store_raw_pixel(dst, 0, 0, 0);
        (*src.tiles.at({0, 0}))[0] = depth == 1 ? 0xa5 : 0x1b;
        (*dst.tiles.at({0, 0}))[0] = depth == 1 ? 0x3c : 0xe4;
        const Rect roi = depth == 1 ? Rect{2, 0, 4, 1} : Rect{1, 0, 2, 1};
        raster_history_detail::Budget b;
        raster_history_detail::copy_roi(src, dst, roi, b);
        check(dst.tiles.at({0, 0})->at(0) == (depth == 1 ? 0x24 : 0xd8),
              "packed Copy1 preserves raw bits/codes and the neighboring target bits");
        src.tiles.clear();
        (*dst.tiles.at({0, 0}))[0] = depth == 1 ? 0xff : 0xe4;
        raster_history_detail::copy_roi(src, dst, roi, b);
        check(dst.tiles.at({0, 0})->at(0) == (depth == 1 ? 0xc3 : 0xc0) && src.tiles.empty(),
              "missing packed source clears only ROI and never materializes source backing");
    }
    Raster gray(7, 7, 16, 100), out(7, 7, 16, 100);
    store_raw_pixel(gray, 3, 3, 0xd300);
    raster_history_detail::Budget b;
    raster_history_detail::copy_roi(gray, out, {3, 3, 1, 1}, b);
    check(raw_pixel(out, 3, 3) == 0xd300, "Copy16 retains alpha-zero latent gray bytes");
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Raster src(512, 512, depth, 100), dst(512, 512, depth, 100);
        store_raw_pixel(dst, 0, 0, ink(depth));
        raster_history_detail::Budget budget;
        raster_history_detail::copy_roi(src, dst, {0, 0, 256, 256}, budget);
        const auto count = depth <= 8 || depth == 32 ? 0u : depth == 64 ? 2u : 1u;
        check(
            dst.tiles.size() == count && src.tiles.empty(),
            "complete missing block defers removal at1/2/8/32; CommonCopy16/24 clears in place and64 retains terminal NextX backing");
        dst.tiles.clear();
        store_raw_pixel(dst, 0, 0, ink(depth));
        raster_history_detail::copy_roi(src, dst, {1, 0, 1, 256}, budget);
        check(dst.tiles.size() == ((depth <= 2 || depth == 32) ? 2u : 1u) && dst.tiles.contains({0, 0}),
              "only1/2/32 partial-width Copy1 materializes the final NextY block");
        raster_history_detail::copy_roi(src, dst, {0, 0, 512, 512}, budget);
        check(dst.tiles.empty(), "exact whole-page CopyAll replaces topology at all seven depths");
        raster_history_detail::copy_roi(src, dst, {0, 0, 513, 513}, budget);
        check(dst.tiles.size() == (depth == 16 || depth == 24 || depth == 64 ? 4u : 0u),
              "oversized original request remains partial Copy after clipping rather than taking whole shortcut");
        store_raw_pixel(src, 0, 0, 0);
        auto& a = *src.tiles.at({0, 0});
        std::fill(a.begin(), a.end(), 0xa5);
        dst.tiles.clear();
        store_raw_pixel(dst, 0, 0, 0);
        std::fill(dst.tiles.at({0, 0})->begin(), dst.tiles.at({0, 0})->end(), 0x5a);
        raster_history_detail::copy_roi(src, dst, {0, 0, 256, 255}, budget);
        const auto stride = std::size_t(256 * depth / 8);
        check(dst.tiles.at({0, 0})->at(stride * 255 - 1) == 0xa5 && dst.tiles.at({0, 0})->at(stride * 255) == 0x5a,
              "full-width partial-height Copy preserves the target's last physical row");
        Raster small(5, 5, depth, 100), small_dst(5, 5, depth, 100);
        store_raw_pixel(small, 0, 0, 0);
        small.tiles.at({0, 0})->back() = 0x3d;
        raster_history_detail::copy_roi(small, small_dst, {0, 0, 5, 5}, budget);
        check(*small.tiles.at({0, 0}) == *small_dst.tiles.at({0, 0}) &&
                  small.tiles.at({0, 0}) != small_dst.tiles.at({0, 0}),
              "whole CopyAll clones raw padding and present-zero backing");
    }
}
void history() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        auto d = fresh(depth);
        const auto id = d.data.active_plane()->common.runtime_identity;
        const auto r = run(d);
        check(r.handled && r.performed && r.changed_pixels == 1 && d.can_undo() && d.modified() &&
                  d.data.active_plane()->common.runtime_identity == id,
              "seven-depth positive Dust publishes one typed ROI history item");
        store_raw_pixel(*d.data.active_plane()->raster, 0, 0, ink(depth));
        d.set_region_selection(rectangle_selection({1, 1, 2, 2}));
        const auto selection = d.region_selection;
        const auto sg = d.region_selection_generation();
        d.data.active_plane()->common.flags[1] = 0;
        d.data.active_plane()->common.flags[2] = 0;
        d.undo();
        check(!d.can_undo() && d.can_redo() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == ink(depth) &&
                  raw_pixel(*d.data.active_plane()->raster, 0, 0) == ink(depth),
              "Undo restores work ROI and preserves later pixels outside it");
        check(d.region_selection == selection && d.region_selection_generation() == sg &&
                  !d.data.active_plane()->common.flags[1] && !d.data.active_plane()->common.flags[2],
              "typed replay preserves later selection visibility and marks");
        d.redo();
        check(raw_pixel(*d.data.active_plane()->raster, 3, 3) == selection_detail::clear_word(depth) &&
                  raw_pixel(*d.data.active_plane()->raster, 0, 0) == ink(depth) && d.can_undo() && !d.can_redo(),
              "Redo lazily captured ROI while retaining outside pixels");
        d = Document(source(depth, 513, 513));
        d.data.layers[0].common.resolution = 200;
        store_raw_pixel(*d.data.active_plane()->raster, 0, 0, selection_detail::clear_word(depth));
        const auto g = d.state_generation();
        const auto storage = run(d, 2, 1, {0, 0, 513, 513});
        check(
            storage.handled && storage.storage_changed && !storage.performed &&
                d.data.active_plane()->raster->tiles.size() == 9 && !d.can_undo() && !d.can_redo() && d.modified() &&
                d.state_generation() == g + 1,
            "backing-only false tail publishes all nine source blocks without new history while latching native raster dirtiness");
    }
    auto empty_owner = fresh();
    const auto empty_result = run(empty_owner, 0, 1, {20, 20, 1, 1});
    check(empty_result.handled && !empty_result.performed && !empty_owner.can_undo() && empty_owner.modified() &&
              empty_owner.data.active_plane()->raster_modified,
          "empty ROI binding latches object-local native dirtiness even without history");
    auto detached = empty_owner;
    detached.data.layers.clear();
    check(!detached.modified(), "detaching the only dirty raster owner removes its contribution to Document modified");
    empty_owner.mark_saved({}, std::make_shared<const Bytes>(encode_cel(empty_owner.data)));
    check(!empty_owner.modified() && !empty_owner.data.active_plane()->raster_modified,
          "normal save clears the live raster dirty latch");
    auto saved = fresh();
    run(saved);
    saved.mark_saved({}, std::make_shared<const Bytes>(encode_cel(saved.data)));
    check(!saved.modified(), "saved positive Dust is clean");
    saved.undo();
    check(saved.modified(), "typed Undo after Save latches raster dirtiness");
    saved.redo();
    check(saved.modified(), "typed Redo remains dirty even when returning to saved bytes");
    auto d = fresh(8);
    auto& image = *d.data.active_plane()->raster;
    image.tiles.clear();
    for (int y = 1; y <= 5; ++y)
        for (int x = 1; x <= 5; ++x)
            if (x == 1 || x == 5 || y == 1 || y == 5)
                store_raw_pixel(image, x, y, 255);
    BinaryMask center(7, 7);
    center.set(3, 3);
    const auto same = d.apply_dust_tool(settings(1, 3), false, {}, &center);
    check(same.handled && !same.changed && same.performed && d.can_undo(),
          "same-value native fill records positive damage history");
    d.undo();
    check(d.can_redo(), "same-value typed item remains replayable");
    d = fresh();
    d.transact("first", [](DocumentData& data) { data.active_plane()->common.name = {1}; });
    d.transact("second", [](DocumentData& data) { data.active_plane()->common.name = {2}; });
    d.undo();
    const auto g = d.state_generation();
    const auto dirty = d.modified();
    auto empty = run(d, 0, 1, {20, 20, 1, 1});
    check(empty.handled && !empty.performed && !empty.storage_changed && d.data.active_plane()->pixels_changed &&
              d.can_undo() && d.can_redo() && d.modified() == dirty && d.state_generation() == g + 1,
          "dirty-only prelude preserves both history directions and the modified revision");
    d.redo();
    check(d.data.active_plane()->common.name == Bytes{2}, "retained future remains the original later edit");
    auto sparse = source(32, 513, 513);
    sparse.layers[0].common.resolution = 200;
    store_raw_pixel(*sparse.active_plane()->raster, 0, 0, 0xffffff);
    d = Document(sparse);
    d.transact("first", [](DocumentData& data) { data.active_plane()->common.name = {1}; });
    d.transact("second", [](DocumentData& data) { data.active_plane()->common.name = {2}; });
    d.undo();
    const auto before_dirty = d.modified();
    const auto backed = run(d, 2, 1, {0, 0, 513, 513});
    check(backed.handled && !backed.performed && backed.storage_changed && d.can_undo() && d.can_redo() &&
              d.modified() == before_dirty,
          "storage-only false tail also retains both history directions");
    auto data = source(32, 513, 513);
    store_raw_pixel(*data.active_plane()->raster, 0, 0, 0xffffff);
    auto second = *data.active_plane();
    second.common.runtime_identity = next_element_identity();
    second.raster = Raster(513, 513, 32, 100);
    store_raw_pixel(*second.raster, 256, 256, 0xff123456);
    data.layers[0].planes.push_back(second);
    d = Document(data);
    const auto multiple = run(d, 2, 1, {255, 255, 4, 4});
    check(multiple.handled && multiple.performed && d.data.layers[0].planes[0].raster->tiles.contains({2, 2}),
          "one positive target publishes read backing from every bound target");
    std::swap(d.data.layers[0].planes[0], d.data.layers[0].planes[1]);
    d.undo();
    check(
        raw_pixel(*d.data.layers[0].planes[0].raster, 256, 256) == 0xff123456 &&
            d.data.layers[0].planes[1].raster->tiles.contains({2, 2}),
        "typed identity resolver follows reordered targets and Undo retains probe backing outside every original work ROI");
    d.redo();
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 256, 256) == 0xffffff,
          "redo resolves reordered targets using lazy opposite ROI");
}
void failures() {
    auto base = fresh();
    const auto encoded = encode_cel(base.data);
    const auto g = base.state_generation();
    int failures{};
    long allocations{};
    {
        auto d = base;
        hooks::count = 0;
        hooks::counting = true;
        const auto result = run(d);
        hooks::counting = false;
        allocations = hooks::count;
        check(result.handled && result.performed, "allocation-count witness executes real Dust publication");
    }
    for (long n = 0; n <= allocations; ++n) {
        auto d = base;
        hooks::fail = n;
        const auto result = run(d);
        hooks::fail = -1;
        if (result.handled) {
            check(result.performed, "successful allocation sweep publishes native history");
            break;
        }
        ++failures;
        check(encode_cel(d.data) == encoded && !d.data.active_plane()->pixels_changed && !d.can_undo() &&
                  !d.can_redo() && !d.modified() && d.state_generation() == g,
              "allocation failure at every preparation boundary preserves content dirty history and generation");
    }
    check(failures > 20, "allocation sweep reaches snapshot and history preparation beyond the kernel");
    for (long n : {0L, allocations / 2, allocations - 1}) {
        auto d = base;
        std::stop_source stop;
        hooks::stop = n;
        hooks::cancellation = &stop;
        const auto result = d.apply_dust_tool(settings(), false, Rect{2, 2, 3, 3}, nullptr, stop.get_token());
        hooks::cancellation = nullptr;
        check(result.cancelled && encode_cel(d.data) == encoded && !d.can_undo() && d.state_generation() == g,
              "stop at early kernel and late history allocations leaves no partial publication");
    }
    for (int action = 0; action < 3; ++action) {
        auto d = fresh();
        hooks::context = &d;
        hooks::action_at = allocations - 1;
        hooks::action=action==0?+[](void* p){auto& d=*static_cast<Document*>(p);d.set_region_selection(d.region_selection);}:action==1?+[](void* p){auto& d=*static_cast<Document*>(p);d.transact("newer",[](DocumentData& data){data.active_plane()->common.name={9};});}:+[](void* p){auto& d=*static_cast<Document*>(p);(*d.data.active_plane()->raster->tiles.at({0,0}))[0]=0x19;};
        const auto result = run(d);
        hooks::action = nullptr;
        check(!result.handled && raw_pixel(*d.data.active_plane()->raster, 3, 3) == ink(32),
              "late reentry invalidates stale outer Dust without writing its candidate");
        if (action == 0)
            check(d.region_selection_generation() == base.region_selection_generation() + 1 && !d.can_undo(),
                  "same-valued selection reentry retains the newer selection generation");
        if (action == 1)
            check(d.can_undo() && d.data.active_plane()->common.name == Bytes{9},
                  "detached history reserve preserves a reentrant newer history item");
        if (action == 2)
            check(d.data.active_plane()->raster->tiles.at({0, 0})->at(0) == 0x19 && !d.can_undo(),
                  "deep source witness detects an untracked in-place backing mutation");
    }
    auto carrier = fresh();
    auto mask = std::make_shared<BinaryMask>(7, 7);
    mask->set(3, 3);
    carrier.set_region_selection({SelectionLayerState::Mask, {0, 0, 7, 7}, {}, mask});
    const auto cg = carrier.state_generation();
    const auto sg = carrier.region_selection_generation();
    hooks::fail = 0;
    const auto rejected = run(carrier);
    hooks::fail = -1;
    check(!rejected.handled && !carrier.can_undo() && !carrier.modified() &&
              !carrier.data.active_plane()->pixels_changed && carrier.state_generation() == cg &&
              carrier.region_selection_generation() == sg && carrier.region_selection.mask == mask &&
              raw_pixel(*carrier.data.active_plane()->raster, 3, 3) == ink(32),
          "failure preparing a masked edit published pixels, history or selection state");
    const auto retry = run(carrier);
    check(retry.handled && retry.performed && carrier.can_undo(), "a masked edit could not be retried");
    auto d = base;
    d.begin_text_preview(123);
    check(!run(d).handled && encode_cel(d.data) == encoded, "active text preview retains exclusive Document ownership");
    d.end_text_preview(123);
    d.data.layers[0].common.flags[2] = 1;
    d.set_region_selection(rectangle_selection({2, 2, 3, 3}));
    d.begin_floating_selection_move("capture");
    const auto fg = d.floating_selection_generation();
    check(d.has_floating_selection() && !run(d).handled && d.floating_selection_generation() == fg,
          "unsettled floating artwork rejects Dust before prelude or history publication");
}
}  // namespace
int main() {
    try {
        copy_literals();
        history();
        failures();
        std::cout << checks << " Dust history checks passed\n";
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
