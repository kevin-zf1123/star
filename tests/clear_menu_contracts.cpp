#include "retas/clear_menu.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_ordinary_vert_clear_fixture.hpp"
#include "vector_combined_clear_middle_fixture.hpp"
#include "native_live_fixture.hpp"
#include "retas/vector_face_archive.hpp"
#include "vector_airbrush_fixture.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "vector_menu_pure_line_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include <algorithm>
#include <iostream>
#include <cstdlib>
#include <new>

namespace fault {
std::size_t at{}, count{};
bool fail{};
std::stop_source* stop{};
void* allocate(std::size_t n) {
    if (at && ++count == at) {
        if (stop)
            stop->request_stop();
        if (fail)
            throw std::bad_alloc();
    }
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
}  // namespace fault
void* operator new(std::size_t n) {
    return fault::allocate(n);
}
void* operator new[](std::size_t n) {
    return fault::allocate(n);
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
namespace {
using namespace retas;
std::size_t checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
void accepted(const ClearMenuResult& r) {
    if (!r.error.empty())
        std::cerr << r.error << '\n';
    check(r.handled && !r.cancelled && !r.stale && r.error.empty(), "Clear driver accepts reconstructed route");
}
DocumentData raster_data(int width = 8, int height = 4, int depth = 32) {
    auto d = make_document(width, height, depth, 144);
    auto& l = d.layers[0];
    l.common.flags[1] = l.common.flags[2] = 1;
    l.common.runtime_operable = true;
    auto& p = l.planes[0];
    p.common.flags[1] = p.common.flags[2] = 1;
    p.raster_modified = false;
    return d;
}
void mark(Raster& r, int x, int y) {
    selection_detail::store_raw_pixel(r, x, y,
                                      r.depth <= 8    ? (1u << r.depth) - 1
                                      : r.depth == 16 ? 255
                                      : r.depth == 24 ? 0
                                      : r.depth == 32 ? 0xff654321ull
                                                      : 0xffff123456789abcull);
}
void raster_routes() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (int state : {1, 2, 3, 4}) {
            auto source = raster_data(8, 4, depth);
            mark(*source.active_plane()->raster, 2, 1);
            mark(*source.active_plane()->raster, 6, 3);
            Document d(source);
            RegionSelection selected;
            selected.state = SelectionLayerState(state);
            selected.bounds = {1, 1, 3, 2};
            selected.carrier_size = {8, 4};
            selected.carrier_dpi = 144;
            if (state >= 3) {
                auto mask = std::make_shared<BinaryMask>(8, 4);
                mask->set(2, 1);
                selected.mask = mask;
            }
            d.set_region_selection(selected);
            const auto result = execute_clear_menu(d);
            accepted(result);
            check(result.raster_items == 1 && result.vector_items == 0 && result.history_recorded && d.can_undo(),
                  "every eligible raster creates one item independent of pixel changes");
            check(d.data.active_plane()->raster_modified, "nonempty history binding latches native raster dirty");
            const auto& out = *d.data.active_plane()->raster;
            check(state == 1 ? out.tiles.empty()
                             : selection_detail::raw_pixel(out, 2, 1) == selection_detail::clear_word(depth),
                  "Full destroys all tiles; rectangle and mask clear selected sample");
            if (state != 1)
                check(selection_detail::raw_pixel(out, 6, 3) ==
                          selection_detail::raw_pixel(*source.active_plane()->raster, 6, 3),
                      "nonFull operation preserves outside pixel");
            d.undo();
            check(selection_detail::raw_pixel(*d.data.active_plane()->raster, 2, 1) ==
                      selection_detail::raw_pixel(*source.active_plane()->raster, 2, 1),
                  "typed Undo restores bound ROI");
            if (state == 1)
                check(selection_detail::raw_pixel(*d.data.active_plane()->raster, 6, 3) ==
                          selection_detail::clear_word(depth),
                      "FullPlane destruction still binds stored B, not expanded mutation extent");
            d.redo();
            check(state == 1 ? selection_detail::raw_pixel(*d.data.active_plane()->raster, 2, 1) ==
                                   selection_detail::clear_word(depth)
                             : selection_detail::raw_pixel(*d.data.active_plane()->raster, 2, 1) ==
                                   selection_detail::clear_word(depth),
                  "Redo retains native partial raster ROI");
        }
}
void gates_empty() {
    auto source = raster_data();
    source.active_plane()->common.flags[2] = 0;
    Document d(source);
    d.set_region_selection(rectangle_selection({1, 1, 3, 2}));
    check(can_clear_menu(d.data, d.region_selection, 1), "query does not require selected child");
    auto r = execute_clear_menu(d);
    accepted(r);
    check(!r.history_recorded && !r.raster_items && !d.can_undo(), "empty Multi produces no history");
    source = raster_data(8, 4);
    source.active_plane()->raster = Raster(1, 1, 32, 144);
    source.active_plane()->common.width = source.active_plane()->common.height = 1;
    Document empty(source);
    empty.set_region_selection(rectangle_selection({5, 1, 2, 2}));
    r = execute_clear_menu(empty);
    accepted(r);
    check(r.history_recorded && r.raster_items == 1 && !empty.data.active_plane()->raster_modified &&
              empty.can_undo() && !empty.modified(),
          "empty ROI retains empty RasterPlane item without dirty binding");
    empty.undo();
    check(!empty.data.active_plane()->raster_modified && empty.can_redo() && !empty.modified(),
          "empty item replay has no PlaneState and cannot latch dirty");
    empty.redo();
    check(!empty.data.active_plane()->raster_modified && !empty.modified(), "empty opposite item remains empty");
    auto multiple = raster_data();
    auto other = raster_data().layers[0];
    multiple.layers.push_back(other);
    multiple.layers[0].common.flags[0] = 1;
    multiple.layers[0].planes[0].common.flags[0] = 1;
    multiple.layers[0].planes[0].common.runtime_operable = false;
    for (auto& l : multiple.layers)
        mark(*l.planes[0].raster, 2, 1);
    Document all(multiple);
    all.set_region_selection(rectangle_selection({1, 1, 3, 2}));
    r = execute_clear_menu(all, ClearMenuOptions{0});
    accepted(r);
    check(r.raster_items == 2 && r.history_recorded,
          "raster driver ignores busy, child operable, scope and app category bits");
    all.undo();
    check(all.data.layers[0].planes[0].raster->pixel(2, 1).a && all.data.layers[1].planes[0].raster->pixel(2, 1).a &&
              !all.can_undo(),
          "one compound Undo restores both physical owners");
}
void alpha_and_dpi() {
    auto source = raster_data();
    source.layers.push_back(raster_data().layers[0]);
    for (auto& l : source.layers)
        mark(*l.planes[0].raster, 2, 1);
    source.active_plane()->common.opacity_mode = 4;
    Document d(source);
    d.set_region_selection(full_selection(8, 4));
    const auto r = execute_clear_menu(d);
    accepted(r);
    check(r.raster_items == 1 && r.document_damage == Rect{},
          "active mode4 restricts every owner loop and skips ordinary damage");
    check(d.data.layers[0].planes[0].raster->pixel(2, 1).a == 0 &&
              d.data.layers[0].planes[0].raster->pixel(2, 1).r == source.layers[0].planes[0].raster->pixel(2, 1).r &&
              d.data.layers[1].planes[0].raster->pixel(2, 1).a != 0,
          "alpha branch preserves RGB and other owners");
    auto mixed = raster_data(8, 4);
    mark(*mixed.active_plane()->raster, 2, 1);
    mixed.active_plane()->raster->resolution = 72;
    Document low(mixed);
    auto mask = std::make_shared<BinaryMask>(8, 4);
    mask->set(2, 1);
    RegionSelection s;
    s.state = SelectionLayerState::Mask;
    s.bounds = {1, 1, 3, 2};
    s.carrier_size = {8, 4};
    s.carrier_dpi = 144;
    s.mask = mask;
    low.set_region_selection(s);
    auto result = execute_clear_menu(low);
    accepted(result);
    check(result.history_recorded && low.data.active_plane()->raster_modified &&
              low.data.active_plane()->raster->pixel(2, 1).a != 0 && result.document_damage == Rect{},
          "actual lower-DPI BOOL0 still retains independent Common-DPI binding and dirty");
}
void mixed_paint() {
    auto source = retas_test::airbrush_fixture();
    auto raster = raster_data(4, 2).layers[0].planes[0];
    mark(*raster.raster, 1, 1);
    auto& owner = source.layers[0];
    owner.common.flags[1] = owner.common.flags[2] = 1;
    owner.planes[0].common.flags[1] = owner.planes[0].common.flags[2] = 1;
    owner.planes.push_back(raster);
    Document d(source);
    d.set_region_selection(full_selection(4, 2));
    const auto result = execute_clear_menu(d, ClearMenuOptions{0x201});
    accepted(result);
    check(result.raster_items == 1 && result.vector_items == 1 && result.history_recorded,
          "mixed Paint/raster owner publishes raster item before single Paint item");
    check(decode_vector_paint_archive(d.data.layers[0]).faces.empty() &&
              d.data.layers[0].planes[1].raster->tiles.empty(),
          "same candidate clears vector Face and raster backing");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).faces.size() == 2 &&
              d.data.layers[0].planes[1].raster->pixel(1, 1).a && !d.can_undo(),
          "one mixed compound Undo restores both branches");
    d.redo();
    check(decode_vector_paint_archive(d.data.layers[0]).faces.empty() &&
              !d.data.layers[0].planes[1].raster->pixel(1, 1).a,
          "mixed Redo restores both branches");
    Document noop(source);
    noop.data.layers[0].planes[1].common.flags[2] = 0;
    noop.set_region_selection(rectangle_selection({0, 0, 1, 1}));
    auto no = execute_clear_menu(noop, ClearMenuOptions{1});
    accepted(no);
    check(no.vector_items == 1 && !no.raster_items && no.history_recorded,
          "Paint prelude records history even when no vector category is enabled");
}
void rejection() {
    auto source = raster_data();
    mark(*source.active_plane()->raster, 2, 1);
    Document d(source);
    d.set_region_selection(rectangle_selection({1, 1, 3, 2}));
    d.transact("old redo", [](auto& data) { data.preview.push_back(0xa7); }, HistorySelection::PreserveCurrent);
    d.undo();
    const auto before = modal_detail::frozen(d.data, {});
    std::stop_source stop;
    stop.request_stop();
    auto r = execute_clear_menu(d, {}, stop.get_token());
    check(r.cancelled && !r.history_recorded && d.can_redo() && modal_detail::data_same(d.data, before),
          "cancelled driver preserves artwork and old Redo");
}
DocumentData vert_paint(unsigned family, bool marked) {
    auto source = decode_cel(retas_test::vector_line_fixture());
    auto& owner = source.layers[0];
    VectorPaintArchive a;
    a.base = decode_vector_line_archive(owner);
    a.base.layer_suffix.clear();
    a.face_high_water.fill(-1);
    a.border.common = owner.planes[0].common;
    if (marked)
        a.base.models[0].value.flags |= 0x10000;
    owner.family = family;
    owner.common.runtime_operable = true;
    owner.common.flags[1] = owner.common.flags[2] = owner.common.flags[3] = 1;
    owner.planes[0].common.flags[1] = owner.planes[0].common.flags[2] = owner.planes[0].common.flags[3] = 1;
    store_vector_paint_archive(owner, a);
    return source;
}
void mixed_vert() {
    for (unsigned family : {0x21200000u, 0x20800000u}) {
        auto source = vert_paint(family, true);
        Document d(source);
        d.set_region_selection(rectangle_selection({0, 0, 32, 24}));
        auto r = execute_clear_menu(d, ClearMenuOptions{0x100});
        accepted(r);
        check(r.vector_items == 1 && r.erased_lines == 1 && r.history_recorded &&
                  decode_vector_paint_archive(d.data.layers[0]).base.lines.empty(),
              "mixed Paint/Select ordinary Vert uses its own deep release and owner collector");
        d.undo();
        auto restored = decode_vector_paint_archive(d.data.layers[0]);
        check(restored.base.lines.size() == 1 && restored.base.models.size() == 1 && restored.base.vertices.size() == 2,
              "mixed Vert typed Undo restores independent topology");
        d.redo();
        check(decode_vector_paint_archive(d.data.layers[0]).base.lines.empty(),
              "mixed Vert typed Redo releases topology again");
    }
    Document invalid(vert_paint(0x21200000u, true));
    invalid.set_region_selection(full_selection(32, 24));
    const auto before = modal_detail::frozen(invalid.data, {});
    auto r = execute_clear_menu(invalid, ClearMenuOptions{0x101});
    check(!r.handled && !r.error.empty() && !invalid.can_undo() && modal_detail::data_same(invalid.data, before),
          "grouped Full rejects native null Region-side dereference rather than substituting deep Vert reset");
    auto source = vert_paint(0x21200000u, false);
    Document unmarked(source);
    unmarked.set_region_selection(rectangle_selection({0, 0, 32, 24}));
    r = execute_clear_menu(unmarked, ClearMenuOptions{0x300});
    accepted(r);
    const auto untouched = decode_vector_paint_archive(unmarked.data.layers[0]);
    check(untouched.base.vertices.size() == 2 && untouched.base.models.size() == 1 &&
              untouched.base.lines.size() == 1 &&
              unmarked.data.layers[0].planes[0].specific == source.layers[0].planes[0].specific,
          "grouped unmarked Vert keeps its own topology lists instead of borrowing Border lists");
    auto pure = decode_cel(pure_clear_research_v2::source(32, 0x21110001, pure_clear_research_v2::Case::PartialMCMark));
    pure.layers[0].common.flags[3] = 0;
    Document generic(pure);
    generic.set_region_selection(rectangle_selection({0, 0, 16, 16}));
    r = execute_clear_menu(generic, ClearMenuOptions{0x100});
    accepted(r);
    check(r.storage_changed && r.erased_lines == 1 && !r.vector_items && !r.history_recorded && !generic.can_undo() &&
              decode_vector_paint_archive(generic.data.layers[0]).base.lines.empty(),
          "generic Paint Pure child materializes without invoking owner Paint history prelude");
}
void vert_history_envelope() {
    auto source = vert_paint(0x21200000u, true);
    auto& owner = source.layers[0];
    auto a = decode_vector_paint_archive(owner);
    a.base.vertices.push_back({2, {768, 128, {1}}, {}});
    a.base.vertices.push_back({3, {896, 128, {1}}, {}});
    a.base.vertices.push_back({4, {1024, 256, {}}, {}});
    auto sub = a.base.subcurves[0];
    sub.index = 1;
    sub.value.vertex_a = 2;
    sub.value.vertex_b = 3;
    sub.value.control_x = 768;
    sub.value.model = 1;
    a.base.subcurves.push_back(sub);
    auto model = a.base.models[0];
    model.index = 1;
    model.value.flags &= ~0x10000u;
    model.value.subcurves = {1};
    model.value.line = 1;
    model.value.scalars = {768, 128, 897, 129, 752, 112, 913, 145};
    a.base.models.push_back(model);
    auto line = a.base.lines[0];
    line.index = 1;
    line.value.members = {{1, 1}};
    line.value.archived_bounds = {752, 112, 913, 145};
    a.base.lines.push_back(line);
    a.base.high_water[0] = 4;
    a.base.high_water[2] = a.base.high_water[3] = a.base.high_water[5] = 1;
    Writer topology, lines, child;
    retas_test::vector_refs(topology, {4, 2, 0, 3, 1});
    retas_test::vector_refs(topology, {1, 0});
    retas_test::vector_refs(lines, {1, 0});
    child.section(topology.data);
    child.section(lines.data);
    owner.planes[0].specific = child.data;
    store_vector_paint_archive(owner, a);
    Document d(source);
    d.set_region_selection(rectangle_selection({0, 0, 32, 24}));
    auto r = execute_clear_menu(d, ClearMenuOptions{0x100});
    accepted(r);
    check(r.erased_lines == 1 && decode_vector_paint_archive(d.data.layers[0]).base.lines.size() == 1,
          "ordinary mixed Vert edit preserves the unmarked Line outside history ROI");
    const auto post = d.data.layers[0].planes[0].specific;
    d.undo();
    const auto restored = decode_vector_paint_archive(d.data.layers[0]);
    check(restored.base.lines.size() == 2 && restored.base.models.size() == 2 && restored.base.vertices.size() == 5 &&
              d.data.layers[0].planes[0].specific == source.layers[0].planes[0].specific,
          "modern partial Paint envelope restores complete Vert child order and isolated Vertex");
    d.redo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines.size() == 1 &&
              d.data.layers[0].planes[0].specific == post,
          "modern whole Vert child history replays without duplicating Border or child owners");
}
void cross_page_pending() {
    auto source = decode_cel(pure_clear_research_v2::source(32, 0x21110001, pure_clear_research_v2::Case::NoMark));
    auto& owner = source.layers[0];
    auto a = decode_vector_paint_archive(owner);
    for (auto& r : a.regions)
        if (r.index == 1) {
            r.index = 33;
            r.value.outer.region = 33;
        }
    for (auto& loop : a.loops)
        if (loop.value.region == 1)
            loop.value.region = 33;
    for (auto& id : a.border.regions)
        if (id == 1)
            id = 33;
    a.face_high_water[1] = 33;
    for (auto& model : a.base.models)
        if (model.index >= 4)
            model.value.flags &= ~0x40u;
    a.base.models[0].value.line = 0;
    a.base.lines[0].value.members.push_back({0, 1});
    a.base.lines[0].value.archived_bounds = {32, 32, 225, 106};
    store_vector_paint_archive(owner, a);
    Document d(source);
    d.set_region_selection(full_selection(16, 16));
    auto r = execute_clear_menu(d, ClearMenuOptions{0x100});
    accepted(r);
    check(r.erased_lines == 1 && r.history_recorded && decode_vector_paint_archive(d.data.layers[0]).base.lines.empty(),
          "Clear materializes pending Regions on page0 and page1 in explicit canonical page order");
    check(decode_vector_paint_archive(d.data.layers[0]).base.models.size() == 4 &&
              decode_vector_paint_archive(d.data.layers[0]).base.vertices.size() == 4,
          "cross-page pending materializer dissolves internal unoutlined geometry");
    d.undo();
    const auto restored = decode_vector_paint_archive(d.data.layers[0]);
    check(restored.base.lines.size() == 1 &&
              std::ranges::find(restored.regions, 33, &VectorPoolRecord<VectorArchiveRegion>::index) !=
                  restored.regions.end(),
          "cross-page Clear Undo restores sparse native Region identities");
    d.redo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines.empty(),
          "cross-page Clear Redo retains valid Region and Line closure");
}
void cache_owner_order() {
    for (bool second_owner : {false, true}) {
        auto source =
            decode_cel(pure_clear_research_v2::source(32, 0x21110001, pure_clear_research_v2::Case::PartialMCMark));
        if (second_owner) {
            auto sibling = raster_data(16, 16).layers[0];
            sibling.planes[0].common.flags[2] = 0;
            source.layers.push_back(std::move(sibling));
        }
        Document d(source);
        d.publish_vector_tool_content(d.data, "seed baseline", d.state_generation(), [] { return true; });
        d.data.layers[0].common.flags[3] = 0;
        d.set_region_selection(rectangle_selection({0, 0, 16, 16}));
        auto r = execute_clear_menu(d, ClearMenuOptions{0x100});
        accepted(r);
        check(r.storage_changed && !r.history_recorded &&
                  decode_vector_paint_archive(d.data.layers[0]).base.lines.empty(),
              "Pure-only Clear changes storage without advancing vector history");
        d.data.layers[0].common.flags[3] = 1;
        d.set_region_selection(full_selection(16, 16));
        r = execute_clear_menu(d, ClearMenuOptions{0});
        accepted(r);
        check(r.vector_items == 1 && r.history_recorded, "next Paint binder captures its retained owner baseline");
        d.undo();
        check(decode_vector_paint_archive(d.data.layers[0]).base.lines.size() == (second_owner ? 0u : 1u),
              "same owner retains old baseline while intervening raster owner rebuilds current post-Clear baseline");
    }
}
void late_failure() {
    auto source = raster_data();
    mark(*source.active_plane()->raster, 2, 1);
    const auto setup = [&] {
        Document d(source);
        d.set_region_selection(rectangle_selection({1, 1, 3, 2}));
        d.transact("old redo", [](auto& q) { q.trailing.push_back(0x71); }, HistorySelection::PreserveCurrent);
        d.undo();
        return d;
    };
    auto probe = setup();
    fault::at = std::numeric_limits<std::size_t>::max();
    fault::count = 0;
    const auto success = execute_clear_menu(probe);
    const auto allocations = fault::count;
    fault::at = 0;
    accepted(success);
    check(allocations > 16, "Clear source, COW, history and final publication allocate independently");
    for (bool fail : {false, true})
        for (auto at :
             {std::size_t(1), allocations / 4, allocations / 2, 3 * allocations / 4, allocations - 1, allocations}) {
            auto d = setup();
            const auto before = modal_detail::frozen(d.data, {});
            const auto generation = d.state_generation();
            std::stop_source stop;
            fault::count = 0;
            fault::fail = fail;
            fault::stop = fail ? nullptr : &stop;
            fault::at = at;
            const auto r = execute_clear_menu(d, {}, stop.get_token());
            fault::at = 0;
            fault::stop = nullptr;
            fault::fail = false;
            check((fail ? !r.handled : r.cancelled) && !r.performed && !r.storage_changed && !r.history_recorded &&
                      !r.raster_items && !r.vector_items && !r.erased_faces && !r.erased_lines &&
                      r.document_damage == Rect{},
                  "allocation refusal or cancellation never reports private Clear effects");
            check(d.state_generation() == generation && d.can_redo() && !d.can_undo() &&
                      modal_detail::data_same(d.data, before),
                  "early and late Clear failures retain source, COW pixels, state generation and old Redo");
        }
}
void atomic_refusal() {
    Document large(raster_data(10001, 10001));
    mark(*large.data.active_plane()->raster, 9999, 9999);
    mark(*large.data.active_plane()->raster, 10000, 10000);
    large.set_region_selection(rectangle_selection({0, 0, 10000, 10000}));
    large.transact("old redo", [](auto& data) { data.preview.push_back(0xa7); }, HistorySelection::PreserveCurrent);
    large.undo();
    const auto before = modal_detail::frozen(large.data, {});
    const auto generation = large.state_generation();
    std::stop_source stop;
    stop.request_stop();
    auto r = execute_clear_menu(large, {}, stop.get_token());
    check(r.cancelled && !r.history_recorded && large.can_redo() && large.state_generation() == generation &&
              modal_detail::data_same(large.data, before),
          "cancelled large clear preserves the redo branch");
    r = execute_clear_menu(large);
    accepted(r);
    auto sample = [&](int x) { return selection_detail::raw_pixel(*large.data.active_plane()->raster, x, x); };
    check(r.history_recorded && r.storage_changed && !large.can_redo() &&
              sample(9999) == selection_detail::clear_word(32) && sample(10000) == 0xff654321u,
          "a sparse selection clears the inside pixel and preserves the outside pixel");
    large.undo();
    check(sample(9999) == 0xff654321u && sample(10000) == 0xff654321u, "large clear restores the boundary tile");
    large.redo();
    check(sample(9999) == selection_detail::clear_word(32) && sample(10000) == 0xff654321u,
          "large clear replays the selected extent");
    auto source = retas_test::airbrush_fixture();
    source.layers[0].common.flags[1] = source.layers[0].common.flags[2] = 1;
    source.layers[0].planes[0].common.flags[1] = source.layers[0].planes[0].common.flags[2] = 1;
    source.layers.push_back(raster_data(4, 2).layers[0]);
    source.layers.back().opaque = true;
    Document late(source);
    late.set_region_selection(full_selection(4, 2));
    const auto original = modal_detail::frozen(late.data, {});
    r = execute_clear_menu(late, ClearMenuOptions{0x201});
    check(!r.handled && !r.erased_faces && !r.erased_lines && !r.performed && !r.storage_changed && !r.raster_items &&
              !r.vector_items && r.document_damage == Rect{} && modal_detail::data_same(late.data, original) &&
              !late.can_undo(),
          "later opaque owner refuses whole transaction and clears earlier private Face statistics");
}
void local_vert_history() {
    namespace f = ordinary_vert_clear_oracle;
    for (int depth : {32, 64})
        for (unsigned family : {0x22100000u, 0x24400000u})
            for (unsigned alias : {0x21210001u, 0x21220001u})
                for (bool global : {false, true}) {
                    auto source = f::point_partial(depth, family, alias, false, false);
                    source.active_plane()->common.color = 0;
                    Document point(source);
                    point.set_region_selection(f::rectangle());
                    const auto execute = [&](Document& document, unsigned flags) {
                        VectorClearMenuResult r;
                        if (!global)
                            return execute_vector_clear_menu(document, {flags, true});
                        const auto all = execute_clear_menu(document, ClearMenuOptions{flags});
                        r.handled = all.handled;
                        r.performed = all.performed;
                        r.history_recorded = all.history_recorded;
                        r.erased_lines = all.erased_lines;
                        return r;
                    };
                    auto result = execute(point, 0x311);
                    check(result.handled && result.history_recorded && result.erased_lines == 1 && point.can_undo(),
                          "local Vert Point binds the participating child in partial VecDraw history");
                    auto expected = f::point_partial(depth, family, alias, true, false);
                    expected.active_plane()->common.color = 0;
                    check(encode_cel(point.data) == encode_cel(expected),
                          "local Vert Point retains independent complete split geometry and allocator output");
                    const auto split = encode_cel(point.data);
                    point.undo();
                    check(decode_vector_line_archive(point.data.layers[0]).lines.size() == 1 &&
                              vector_line_plane_references(point.data.layers[0].planes[0]).size() == 1,
                          "Point Undo restores the complete original Line crossing the narrow Scope");
                    const auto restored = decode_vector_line_archive(point.data.layers[0]);
                    check(restored.vertices.size() == 2 && restored.subcurves.size() == 1 &&
                              restored.lines[0].value.archived_bounds == VectorBounds{-2, 126, 515, 131},
                          "Point Undo restores original endpoints, membership and saved bounds");
                    point.redo();
                    check(encode_cel(point.data) == split,
                          "Point Redo restores the complete independently checked split output");
                    Document miss(source);
                    miss.set_region_selection(f::rectangle());
                    result = execute(miss, 0x305);
                    check(result.handled && !result.performed && result.history_recorded && miss.can_undo(),
                          "positive contain-miss Scope records history even with zero worker damage");
                    const auto unchanged = encode_cel(miss.data);
                    miss.undo();
                    check(encode_cel(miss.data) == unchanged && miss.can_redo(),
                          "contain-miss Undo preserves every source field");
                    miss.redo();
                    check(encode_cel(miss.data) == unchanged, "contain-miss Redo preserves every source field");
                    auto siblings = f::whole(depth, family, alias, 1, false, true);
                    siblings.layers[0].current_plane = 1;
                    for (auto& child : siblings.layers[0].planes) {
                        child.common.flags[1] = 1;
                        child.common.color = 0;
                        child.common.runtime_identity = next_element_identity();
                    }
                    Document multiple(siblings);
                    multiple.set_region_selection(rectangle_selection({0, 0, 32, 24}));
                    result = execute(multiple, 0x300);
                    check(result.handled && result.history_recorded && result.erased_lines == 2,
                          "local partial history collects every eligible Vert child with a nonfirst current child");
                    const auto after = encode_cel(multiple.data);
                    multiple.undo();
                    check(decode_vector_line_archive(multiple.data.layers[0]).lines.size() == 2,
                          "local multi-child Undo restores both LC lists");
                    multiple.redo();
                    check(encode_cel(multiple.data) == after,
                          "local multi-child Redo restores complete deletion output");
                }
}

void partial_paint_cache_history() {
    namespace f = combined_clear_middle_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool global : {false, true}) {
                const auto source = decode_cel(f::source(depth, alias));
                const auto expected = retas_test::live_vector_literal(f::want(depth, alias));
                Document d(source);
                d.set_region_selection(rectangle_selection({6, 5, 2, 2}));
                if (global) {
                    const auto r = execute_clear_menu(d, ClearMenuOptions{0x301});
                    check(r.handled && r.history_recorded,
                          "global partial Paint Clear closes old/new zero cache ownership");
                } else {
                    const auto r = execute_vector_clear_menu(d, {0x301, true});
                    check(r.handled && r.history_recorded,
                          "local partial Paint Clear closes old/new zero cache ownership");
                }
                check(encode_cel(d.data) == encode_cel(expected),
                      "partial Paint Clear keeps independently authored complete edited CEL");
                const auto edited = d.data.composite(depth);
                d.undo();
                auto old = decode_vector_paint_archive(d.data.layers[0]);
                check(old.base.models.size() == 8 && old.base.lines.size() == 1 &&
                          old.base.lines[0].value.members.size() == 4 &&
                          d.data.composite(depth).same_pixels(source.composite(depth)),
                      "partial Paint Undo restores all rod members and complete pixels");
                const auto old6 = std::ranges::find(old.base.models, 6, &VectorPoolRecord<VectorModelCurve>::index);
                check(old6 != old.base.models.end() && old6->value.scalars == std::array<int, 8>{},
                      "partial Paint Undo restores the original zero MC cache");
                d.redo();
                auto again = decode_vector_paint_archive(d.data.layers[0]);
                check(again.base.models.size() == 7 && again.base.lines.size() == 2 &&
                          d.data.composite(depth).same_pixels(edited),
                      "partial Paint Redo restores split ownership and complete edited pixels");
            }
}

}  // namespace
int main() {
    try {
        partial_paint_cache_history();
        local_vert_history();
        raster_routes();
        gates_empty();
        alpha_and_dpi();
        mixed_paint();
        rejection();
        atomic_refusal();
        cache_owner_order();
        mixed_vert();
        vert_history_envelope();
        cross_page_pending();
        late_failure();
        std::cout << checks << " Clear menu driver checks passed\n";
    } catch (const std::exception& e) {
        fault::at = 0;
        std::cerr << "check " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
