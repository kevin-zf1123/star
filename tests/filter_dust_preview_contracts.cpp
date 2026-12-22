#include "retas/filters.hpp"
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
void status_and_history() {
    auto d = failure_source();
    const auto before = encode_cel(d.data);
    auto preview = d.capture_dust_filter_preview();
    auto shared = preview;
    const auto result = preview.run(settings());
    check(result.status == DustFilterStatus::WorkerFailed && result.changed_pixels == 1 && preview.ready() &&
              encode_cel(d.data) == before && !d.modified(),
          "cached normal false prepares partial writes without touching live content or dirty state");
    const auto committed = d.commit_dust_filter_preview(preview);
    check(committed.applied() && committed.changed_pixels == 1 && d.can_undo() && !preview.ready() && !shared.ready(),
          "valid cached normal false accepts as1219 and consumes all token aliases");
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 15, 15) == 0 && d.data.layers[0].planes[0].raster_modified &&
              !d.data.layers[0].planes[1].raster_modified,
          "cached binding skips the empty child's entire dirty latch");
    d.undo();
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 15, 15) == 200,
          "cached history primary comes from pre-preview baseline");
    d.redo();
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 15, 15) == 0,
          "cached Redo captures the prepared output lazily");
    check(shared.run(settings()).rejected() && d.commit_dust_filter_preview(shared).rejected(),
          "a consumed preview cannot be recomputed or accepted twice");
    d = failure_source();
    preview = d.capture_dust_filter_preview();
    check(preview.run(settings(), false).status == DustFilterStatus::WorkerFailed,
          "preview-disabled preparation runs the uncached driver");
    check(d.commit_dust_filter_preview(preview).status == DustFilterStatus::WorkerFailed && !d.can_undo() &&
              d.data.layers[0].planes[1].raster_modified && raw_pixel(*d.data.layers[0].planes[0].raster, 15, 15) == 0,
          "uncached false tail retains both child bindings and earlier writes without cached history");
    d = fresh();
    d.transact("future", [](DocumentData& data) { data.layers[0].common.name = {9}; });
    d.undo();
    d.mark_saved({}, std::make_shared<const Bytes>(encode_cel(d.data)));
    d.data.layers[0].common.flags[2] = 0;
    preview = d.capture_dust_filter_preview();
    check(preview.run(settings()).status == DustFilterStatus::Skipped && preview.ready(),
          "skipped marked driver still creates a valid cache");
    check(d.commit_dust_filter_preview(preview).applied() && d.can_undo() && !d.can_redo() && d.modified() &&
              raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
          "cached skipped accepts an identity item and clears the previous Redo branch");
    d = failure_source(true);
    preview = d.capture_dust_filter_preview();
    preview.run(settings());
    check(d.commit_dust_filter_preview(preview).applied() && !d.data.layers[0].planes[0].raster_modified &&
              d.data.layers[0].planes[1].raster_modified,
          "a later larger child binds independently when child0 selection is empty");
    d.undo();
    check(raw_pixel(*d.data.layers[0].planes[1].raster, 15, 15) == 200,
          "cached independent later-child history restores the write that uncached empty common history retains");
    d = failure_source(true);
    preview = d.capture_dust_filter_preview();
    preview.run(settings(), false);
    check(d.commit_dust_filter_preview(preview).applied() && !d.modified() && d.can_undo(),
          "preview-disabled success keeps the uncached empty common history clean");
    d.undo();
    check(raw_pixel(*d.data.layers[0].planes[1].raster, 15, 15) == 0,
          "uncached prepared empty item leaves its unbound later-child write in place");
    d = Document(source());
    d.region_selection = rectangle_selection({20, 20, 3, 3});
    preview = d.capture_dust_filter_preview();
    check(preview.run(settings()).status == DustFilterStatus::WorkerFailed,
          "outside selection makes a ready empty worker cache");
    check(d.commit_dust_filter_preview(preview).applied() && d.can_undo() && !d.modified(),
          "cached zero bindings still enqueue an empty clean item");
    d.undo();
    d.redo();
    check(!d.modified(), "empty cached Undo and Redo do not manufacture dirtiness");
    d.transact("generic", [](DocumentData& data) { data.layers[0].common.name = {7}; });
    d.mark_saved({}, std::make_shared<const Bytes>(encode_cel(d.data)));
    d.undo();
    d.undo();
    d.redo();
    d.redo();
    check(!d.modified() && d.data.layers[0].common.name == Bytes{7},
          "empty cached and generic history retain their separate Save tokens across replay");
}
void baseline_and_mapping() {
    auto d = fresh();
    auto preview = d.capture_dust_filter_preview();
    check(preview.run(settings()).changed_pixels == 1, "first private preview changes its baseline point");
    auto zero = settings();
    zero.size_px = 0;
    check(preview.run(zero).changed_pixels == 0 && d.commit_dust_filter_preview(preview).applied() &&
              raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
          "a subsequent preview starts from baseline rather than accumulating prior output");
    auto data = source(8, 32, 32);
    data.layers[0].planes[0] = plane(64, 64, 8, 200);
    data.layers[0].planes[0].common.flags[2] = 0;
    auto p = plane(32, 32, 8, 50);
    store_raw_pixel(*p.raster, 3, 4, 200);
    data.layers[0].planes.push_back(p);
    d = Document(data);
    d.region_selection = rectangle_selection({5, 6, 4, 5}, {}, {32, 32});
    preview = d.capture_dust_filter_preview();
    check(preview.run(settings()).applied() && d.commit_dust_filter_preview(preview).applied(),
          "cached preparation admits selected mixed DPI");
    store_raw_pixel(*d.data.layers[0].planes[1].raster, 12, 14, 199);
    store_raw_pixel(*d.data.layers[0].planes[1].raster, 3, 4, 201);
    std::swap(d.data.layers[0].planes[0], d.data.layers[0].planes[1]);
    d.undo();
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 3, 4) == 200 &&
              raw_pixel(*d.data.layers[0].planes[0].raster, 12, 14) == 199,
          "cached history uses each child DPI rather than child0 common window and resolves reordered identities");
    d.redo();
    check(raw_pixel(*d.data.layers[0].planes[0].raster, 3, 4) == 201,
          "cached lazy opposite uses that child's own history ROI");
    for (double carrier : {50., 100., 400.}) {
        data = source(8, 9, 9);
        data.base.dpi = 300;
        data.layers[0].planes[0] = plane(17, 17, 8, 200);
        store_raw_pixel(*data.active_plane()->raster, 5, 5, 200);
        d = Document(data);
        d.region_selection = {
            SelectionLayerState::Mask, {0, 0, 8, 8}, {}, std::make_shared<const BinaryMask>(9, 9), {9, 9}};
        d.region_selection.carrier_dpi = carrier;
        preview = d.capture_dust_filter_preview();
        preview.run(settings());
        check(d.commit_dust_filter_preview(preview).applied() &&
                  raw_pixel(*d.data.active_plane()->raster, 5, 5) == (carrier == 100 ? 200u : 0u),
              "cached worker retains independent owner/plane and physical carrier cleanup scales");
    }
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        d = Document(source(depth));
        preview = d.capture_dust_filter_preview();
        const auto r = preview.run(settings());
        check(r.applied() && !r.storage_changed && r.changed_pixels == 0 && !d.modified(),
              "seven-depth no-write preview leaves live backing absent");
        check(d.commit_dust_filter_preview(preview).applied() && d.modified() && d.can_undo() &&
                  d.data.active_plane()->raster->tiles.empty(),
              "seven-depth no-write cache still binds native dirty history");
        d.mark_saved({}, std::make_shared<const Bytes>(encode_cel(d.data)));
        d.undo();
        check(d.modified(), "cached Undo after Save restores the native dirty latch");
    }
    d = fresh();
    auto extra = plane(7, 7);
    extra.common.flags[1] = 0;
    extra.common.flags[2] = 0;
    store_raw_pixel(*extra.raster, 2, 2, 177);
    const auto backing = extra.raster->tiles.at({0, 0});
    d.data.layers[0].planes.push_back(extra);
    Plane foreign;
    foreign.family = 0x40000010;
    foreign.opaque = true;
    foreign.opaque_record = {9, 8, 7};
    d.data.layers[0].planes.push_back(foreign);
    preview = d.capture_dust_filter_preview();
    preview.run(settings());
    check(d.commit_dust_filter_preview(preview).applied() && d.data.layers[0].planes[1].raster_modified &&
              !d.data.layers[0].planes[2].raster_modified && d.data.layers[0].planes[2].opaque_record == Bytes{9, 8, 7},
          "cached binding includes hidden unmarked raster children while preserving nonraster opaque records");
    check(d.data.layers[0].planes[1].raster->tiles.at({0, 0}) == backing &&
              raw_pixel(*d.data.layers[0].planes[1].raster, 2, 2) == 177,
          "binding an unexecuted raster retains its existing live COW backing pointer");
    d = fresh();
    (*d.data.active_plane()->raster->tiles.at({0, 0})).back() = 0x5a;
    const auto bytes = *d.data.active_plane()->raster->tiles.at({0, 0});
    preview = d.capture_dust_filter_preview();
    preview.run(settings());
    d.commit_dust_filter_preview(preview);
    d.undo();
    check(*d.data.active_plane()->raster->tiles.at({0, 0}) == bytes,
          "whole-page cached history retains full physical tail bytes");
}
void refusal_and_currency() {
    auto base = fresh();
    const auto before = encode_cel(base.data);
    long capture_count{}, run_count{}, commit_count{};
    {
        auto d = base;
        hooks::count = 0;
        hooks::counting = true;
        auto p = d.capture_dust_filter_preview();
        hooks::counting = false;
        capture_count = hooks::count;
        hooks::count = 0;
        hooks::counting = true;
        p.run(settings());
        hooks::counting = false;
        run_count = hooks::count;
        hooks::count = 0;
        hooks::counting = true;
        d.commit_dust_filter_preview(p);
        hooks::counting = false;
        commit_count = hooks::count;
    }
    for (long i = 0; i < capture_count; ++i) {
        auto d = base;
        hooks::fail = i;
        bool refused{};
        try {
            d.capture_dust_filter_preview();
        } catch (const std::exception&) {
            refused = true;
        }
        hooks::fail = -1;
        check(refused && encode_cel(d.data) == before && !d.modified() && !d.can_undo(),
              "capture allocation refusal preserves all live state");
    }
    for (long i = 0; i < run_count; ++i) {
        auto d = base;
        auto p = d.capture_dust_filter_preview();
        hooks::fail = i;
        const auto r = p.run(settings());
        hooks::fail = -1;
        check(r.rejected() && !p.ready() && encode_cel(d.data) == before && !d.modified() && !d.can_undo(),
              "worker allocation refusal discards the complete private preview");
    }
    for (long i = 0; i < commit_count; ++i) {
        auto d = base;
        auto p = d.capture_dust_filter_preview();
        p.run(settings());
        hooks::fail = i;
        const auto r = d.commit_dust_filter_preview(p);
        hooks::fail = -1;
        check(
            r.rejected() && p.ready() && encode_cel(d.data) == before && !d.modified() && !d.can_undo(),
            "cached history preparation allocation refusal keeps the live document unchanged and the token retryable");
    }
    check(capture_count > 0 && run_count > 0 && commit_count > 0,
          "allocation witnesses exercise capture worker and final history preparation");
    for (long i : {0L, commit_count / 2, commit_count - 1}) {
        auto d = base;
        auto p = d.capture_dust_filter_preview();
        p.run(settings());
        std::stop_source stop;
        hooks::stop = i;
        hooks::cancellation = &stop;
        const auto r = d.commit_dust_filter_preview(p, stop.get_token());
        hooks::cancellation = nullptr;
        check(r.cancelled() && p.ready() && encode_cel(d.data) == before && !d.can_undo() && !d.modified(),
              "early middle and late stop cannot publish a cached candidate");
        check(d.commit_dust_filter_preview(p).applied(),
              "stopped history preparation can retry the unchanged ready token");
    }
    for (int mode = 0; mode < 3; ++mode) {
        auto d = fresh();
        auto p = d.capture_dust_filter_preview();
        p.run(settings());
        hooks::context = &d;
        hooks::action_at = commit_count - 1;
        hooks::action=mode==0?+[](void* p){auto& d=*static_cast<Document*>(p);d.set_region_selection(d.region_selection);}:mode==1?+[](void* p){static_cast<Document*>(p)->transact("newer",[](DocumentData& data){data.active_plane()->common.name={9};});}:+[](void* p){auto& d=*static_cast<Document*>(p);(*d.data.active_plane()->raster->tiles.at({0,0}))[0]=19;};
        const auto r = d.commit_dust_filter_preview(p);
        hooks::action = nullptr;
        check(r.rejected() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
              "late selection content or raw backing reentry rejects cached publication");
        if (mode == 0)
            check(d.region_selection_generation() == 1 && !d.can_undo(),
                  "stale cached selection keeps the newer equal-valued generation");
        if (mode == 1)
            check(d.can_undo() && d.data.active_plane()->common.name == Bytes{9},
                  "newer content history survives cached refusal");
        if (mode == 2)
            check(raw_pixel(*d.data.active_plane()->raster, 0, 0) == 19 && !d.can_undo(),
                  "untracked in-place changes survive the deep baseline guard");
    }
    struct Reentry {
        Document* document;
        DustFilterPreview* preview;
        bool refused{};
    };
    for (long i : {1L, commit_count / 2, commit_count - 1}) {
        auto d = base;
        auto p = d.capture_dust_filter_preview();
        p.run(settings());
        auto alias = p;
        Reentry context{&d, &alias};
        hooks::context = &context;
        hooks::action_at = i;
        hooks::action = +[](void* p) {
            auto& c = *static_cast<Reentry*>(p);
            auto zero = settings();
            zero.size_px = 0;
            c.refused = c.preview->run(zero).rejected();
        };
        const auto r = d.commit_dust_filter_preview(p);
        hooks::action = nullptr;
        check(
            context.refused && r.applied() && !alias.ready() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == 0,
            "aliased run during early candidate copy or late history allocation is refused without replacing the owned prepared output");
    }
    {
        auto d = base;
        auto p = d.capture_dust_filter_preview();
        Reentry context{&d, &p};
        hooks::context = &context;
        hooks::action_at = run_count / 2;
        hooks::action = +[](void* p) {
            auto& c = *static_cast<Reentry*>(p);
            c.refused = c.document->commit_dust_filter_preview(*c.preview).rejected();
        };
        const auto r = p.run(settings());
        hooks::action = nullptr;
        check(context.refused && r.applied() && p.ready() && !d.can_undo() && !d.modified(),
              "commit reentry cannot consume a preview while its worker is preparing it");
    }
    {
        auto d = base;
        auto p = d.capture_dust_filter_preview();
        auto request = settings();
        hooks::context = &request;
        hooks::action_at = 0;
        hooks::action = +[](void* p) { static_cast<DustSettings*>(p)->size_px = 0; };
        const auto r = p.run(request);
        hooks::action = nullptr;
        check(request.size_px == 0 && r.changed_pixels == 1 && d.commit_dust_filter_preview(p).applied() &&
                  raw_pixel(*d.data.active_plane()->raster, 3, 3) == 0,
              "worker freezes its parameter packet before an allocator callback changes the caller's settings");
    }
    auto d = base;
    auto p = d.capture_dust_filter_preview();
    p.run(settings());
    Document other(d);
    check(other.commit_dust_filter_preview(p).rejected() && !other.modified(),
          "an identical Document copy cannot accept another owner's preview token");
    std::stop_source stop;
    stop.request_stop();
    check(p.run(settings(), true, stop.get_token()).cancelled() && !p.ready() &&
              d.commit_dust_filter_preview(p).rejected(),
          "cancelled rerun invalidates a previous ready cache");
    p = d.capture_dust_filter_preview();
    p.run(settings());
    d.begin_text_preview(123);
    check(d.commit_dust_filter_preview(p).rejected() && encode_cel(d.data) == before,
          "competing modal ownership rejects cached acceptance");
    d.end_text_preview(123);
    d = fresh();
    auto mask = std::make_shared<BinaryMask>(7, 7);
    mask->set(3, 3);
    d.region_selection = {SelectionLayerState::Mask, {0, 0, 7, 7}, {}, mask, {7, 7}};
    p = d.capture_dust_filter_preview();
    p.run(settings());
    mask->set(0, 0);
    check(d.commit_dust_filter_preview(p).rejected() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200 &&
              d.region_selection.mask->test(0, 0) && !d.can_undo(),
          "deep physical selection witness rejects an untracked in-place mask change");
    d = fresh();
    d.data.layers[0].planes.push_back(plane(8192, 8192));
    d.data.layers[0].planes.push_back(plane(8192, 8192));
    p = d.capture_dust_filter_preview();
    const auto result = p.run(settings());
    check(result.applied() && result.changed_pixels == 1 && p.ready() && !d.modified() && !d.can_undo() &&
              raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200,
          "preview a sparse multi-plane drawing without publishing changes");
    check(d.commit_dust_filter_preview(p).applied() && raw_pixel(*d.data.active_plane()->raster, 3, 3) == 0,
          "commit the dust removal and retain empty siblings");
    d.undo();
    check(raw_pixel(*d.data.active_plane()->raster, 3, 3) == 200, "large dust removal undo");
    d = fresh();
    auto broad = std::make_shared<BinaryMask>(8192, 8192);
    broad->set(3, 3);
    d.region_selection = {SelectionLayerState::Mask, {0, 0, 7, 7}, {}, broad, {8192, 8192}};
    p = d.capture_dust_filter_preview();
    check(p.run(settings()).applied() && p.ready(), "selection with a larger carrier remains usable");
    broad->set(8191, 8191);
    check(d.commit_dust_filter_preview(p).rejected() && !d.modified() && !d.can_undo(),
          "a change outside the viewport invalidates a preview of the shared carrier");
}
}  // namespace
int main() {
    try {
        status_and_history();
        baseline_and_mapping();
        refusal_and_currency();
        std::cout << checks << " Dust preview checks passed\n";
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
