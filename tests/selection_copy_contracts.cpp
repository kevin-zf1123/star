#include "retas/clipboard.hpp"
#include "retas/fill.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/document/selection/selection_raster.hpp"
#include "../src/document/selection/selection_copy.hpp"
#include "vector_document_geometry_fixture.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
using namespace retas;
namespace {
int checks{};
long fail_after = -1;
std::size_t hook_size{}, last_allocation{}, watch_node{};
int node_allocations{}, skip{};
bool fired{};
Document* changed{};
int change_kind{};
std::stop_source* cancelled{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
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
DocumentData fixture(int w = 8, int h = 8, int depth = 32) {
    auto d = make_document(w, h);
    auto& l = d.layers[0];
    l.common.flags[2] = 1;
    l.common.depth = depth;
    auto& p = l.planes[0];
    p.common.flags[2] = 1;
    p.common.depth = depth;
    p.raster = Raster(w, h, depth);
    return d;
}
const Raster& pixels(const SelectionCopyPacket& p) {
    return *p.layers->at(0).planes.at(0).raster;
}
void query() {
    Document d(fixture());
    d.vector_indication_active = true;
    check(!d.can_copy_selection() && !d.copy_selection() && !d.copy_selection({}) && !d.can_undo(),
          "state0 raster rejects even with global indication active");
    d.set_region_selection(full_selection(8, 8));
    d.data.layers[0].common.flags[0] = 1;
    d.data.layers[0].common.runtime_operable = false;
    check(d.can_copy_selection(), "COPY query bypasses busy and operable gates");
    const auto p = d.copy_selection();
    check(p && !p->layers && p->capture_frame == Rect{} && !d.can_undo() && !d.modified(),
          "worker operable gate can yield an admitted empty holder without history");
    for (auto f : {0x10000100u, 0x10008000u, 0x18004000u, 0x11000800u, 0x11001000u, 0x21200000u, 0x40020000u}) {
        auto q = fixture();
        q.layers[0].family = f;
        Document e(q);
        e.set_region_selection(full_selection(8, 8));
        check(e.can_copy_selection(), "native exact family query table admits known source");
    }
    for (auto f : {0x22100000u, 0x24400000u, 0x20000200u, 0x20000100u, 0x40000200u, 0x40001000u}) {
        auto q = fixture();
        q.layers[0].family = f;
        Document e(q);
        e.set_region_selection(full_selection(8, 8));
        check(!e.can_copy_selection(), "internal worker availability does not widen public COPY query");
    }
    for (auto f : {0x40000800u, 0x48040800u}) {
        auto q = fixture();
        q.layers[0].family = f;
        Document e(q);
        check(e.can_copy_selection(), "Text query has separate first-visible-child shortcut without selection");
        rejects([&] { e.copy_selection(); }, "Text COPY remains outside canonical raster execute certificate");
    }
    d = Document(fixture());
    d.set_region_selection(full_selection(8, 8));
    d.data.layers[0].planes[0].common.flags[2] = 0;
    check(d.can_copy_selection(), "query rechecks owner selection rather than child marker");
    rejects([&] { d.copy_selection(); }, "unsafe native zero-child clone rejects atomically");
    check(!d.can_undo() && !d.modified(), "zero-child rejection publishes no history or dirty state");
    d.data.layers[0].common.flags[1] = 0;
    check(!d.can_copy_selection(), "hidden selected owner does not admit COPY");
    auto data = fixture();
    data.layers[0].family = 0x21200000;
    data.layers[0].planes[0].family = 0x21110001;
    d = Document(data);
    d.application_vector_selection_flags = 0x320;
    d.vector_indication_active = true;
    check(!d.can_copy_selection(), "primitive query reads owner summary rather than global indication");
    d.data.layers[0].common.flags[3] = 1;
    check(d.can_copy_selection(), "primitive query admits owner summary without active bitmap selection");
    d.application_vector_selection_flags = 0x321;
    check(!d.can_copy_selection(), "bitmap preference bit0 requires active selection even with vector owner summary");
}
void seven_depths() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64})
        for (int state : {1, 2, 3, 4}) {
            auto data = fixture(8, 8, depth);
            auto& r = *data.active_plane()->raster;
            const auto value = depth == 1    ? 1ull
                               : depth == 2  ? 3ull
                               : depth == 8  ? 173ull
                               : depth == 16 ? 0x8a93ull
                               : depth == 24 ? 0x123456ull
                               : depth == 32 ? 0x80432110ull
                                             : 0x8123123456789abcull;
            selection_detail::store_raw_pixel(r, 2, 2, value);
            selection_detail::store_raw_pixel(r, 3, 2, value);
            const auto before = r;
            Document d(data);
            auto mask = std::make_shared<BinaryMask>(8, 8);
            mask->set(2, 2);
            RegionSelection s{SelectionLayerState(state), {2, 2, 2, 1}, {}, mask, {8, 8}};
            d.set_region_selection(s);
            const auto packet = d.copy_selection();
            check(packet && packet->layers && packet->source_is_current_document,
                  "seven native depths produce a COPY holder");
            check(selection_detail::raw_pixel(pixels(*packet), 2, 2) == value,
                  "selected raw samples survive COPY without quantization");
            check(state <= 2
                      ? selection_detail::raw_pixel(pixels(*packet), 3, 2) == value
                      : selection_detail::raw_pixel(pixels(*packet), 3, 2) == selection_detail::clear_word(depth),
                  "rectangle versus forward mask follows native payload semantics");
            check(modal_detail::raster_same(*d.data.active_plane()->raster, before) && d.region_selection == s &&
                      !d.has_floating_selection() && !d.can_undo() && !d.modified(),
                  "COPY does not cut source, alter selection, create floating content or history");
            check(packet->capture_frame == Rect{2, 2, 2, 1} && packet->tight_bounds == packet->capture_frame,
                  "raster bounds are the untightened selection request even for FullPlane");
        }
}
void physical_and_modes() {
    for (int depth : {32, 64})
        for (bool full : {false, true}) {
            auto data = fixture(257, 1, depth);
            auto& r = *data.active_plane()->raster;
            r.set_pixel(0, 0, Pixel::rgba8(255, 255, 255, 128));
            r.set_pixel(256, 0, {1234, 4321, 5678, 0});
            r.tiles.at({1, 0})->back() = 47;
            data.active_plane()->common.opacity_mode = 5;
            Document d(data);
            d.set_region_selection(full ? full_selection(257, 1) : rectangle_selection({0, 0, 257, 1}));
            const auto before = *d.data.active_plane()->raster;
            auto packet = d.copy_selection();
            check(pixels(*packet).pixel(0, 0).a == (depth == 32 && !full ? 0 : 32896),
                  "only partial actual32 mode5 keys white; FullPlane and WORD preserve alpha");
            check(modal_detail::raster_same(*d.data.active_plane()->raster, before),
                  "COPY skips reverse mask, source clear and source Optimize");
            check(pixels(*packet).tiles.at({1, 0})->back() == 47 &&
                      pixels(*packet).tiles.at({1, 0}) != d.data.active_plane()->raster->tiles.at({1, 0}),
                  "physical edge padding and A0 backing are independently owned");
            auto tile = pixels(*packet).tiles.at({1, 0});
            tile->back() = 91;
            check(d.data.active_plane()->raster->tiles.at({1, 0})->back() == 47,
                  "mutable public packet tile cannot mutate source backing");
            d.data.active_plane()->raster->tiles.at({1, 0})->back() = 17;
            check(tile->back() == 91, "source physical edits cannot mutate published packet backing");
        }
    auto data = fixture(257, 1);
    data.active_plane()->raster->set_pixel(256, 0, {});
    Document d(data);
    d.set_region_selection(full_selection(257, 1));
    auto p = d.copy_selection();
    check(pixels(*p).tiles.contains({1, 0}), "FullPlane retains present-zero physical blocks");
    d.set_region_selection(rectangle_selection({-4, -3, 400, 200}));
    p = d.copy_selection();
    check(p->tight_bounds == Rect{-4, -3, 400, 200} && p->capture_frame == p->tight_bounds,
          "COPY retains oversized frame without allocating a paste preview helper");
}
void metadata_and_targets() {
    for (auto family : {0x10000100u, 0x10008000u, 0x18004000u}) {
        auto data = fixture();
        auto& l = data.layers[0];
        l.family = family;
        l.common.opacity_mode = 5;
        l.common.field_14 = 81;
        l.common.position = {Length{3, 2, 100}, Length{-8, 1, 144}};
        l.common.x = 4;
        l.common.y = -2;
        l.common.flags = {7, 1, 1, 1, 1};
        auto& p = l.planes[0];
        p.common.opacity_mode = 4;
        p.common.field_14 = 91;
        p.common.position = l.common.position;
        p.common.x = 99;
        p.common.y = -77;
        p.common.color = 0x123456789abcdef0ull;
        p.common.opacity = 31;
        p.common.flags[0] = 1;
        p.common.runtime_operable = false;
        Document d(data);
        d.set_region_selection(rectangle_selection({8, -4, 2, 2}, {-3, 5}, {8, 8}));
        const auto packet = d.copy_selection();
        const auto& out = packet->layers->front();
        const auto& child = out.planes[0];
        check(out.common.opacity_mode == 1 && out.common.field_14 == -1 && out.common.position[0].unit == -1 &&
                  out.common.position[0].reference == 0,
              "no-live owner uses subset clone and factory mode/typed-position/field14 defaults");
        check(child.common.opacity_mode == 4 && child.common.field_14 == -1 && child.common.position[0].unit == -1 &&
                  child.common.x == 99 && child.common.y == -77 && child.common.opacity == 31 &&
                  child.common.color == p.common.color && !child.common.runtime_operable,
              "child mode and subset fields survive independently of operable/busy gates");
        check(out.common.x == 4 && out.common.y == -2 && packet->capture_frame == Rect{5, 1, 2, 2},
              "owner placement and document selection frame retain separate coordinates");
    }
    auto data = fixture();
    auto second = data.layers[0].planes[0];
    second.common.runtime_identity = next_element_identity();
    second.common.flags[2] = 0;
    data.layers[0].planes.push_back(second);
    Document d(data);
    d.set_region_selection(full_selection(8, 8));
    check(d.copy_selection()->layers->front().planes.size() == 1,
          "one selected owner copies selected visible children only");
    auto hidden = data.layers[0];
    hidden.common.runtime_identity = next_element_identity();
    hidden.common.flags[1] = 0;
    data.layers.push_back(hidden);
    d = Document(data);
    d.set_region_selection(full_selection(8, 8));
    auto packet = d.copy_selection();
    check(
        packet->layers->size() == 1 && packet->layers->front().planes.size() == 2 &&
            packet->layers->front().current_plane == 0 && packet->layers->front().planes[0].common.flags[2] &&
            !packet->layers->front().planes[1].common.flags[2],
        "hidden selected owner contributes to count before filtering; payload current/selection normalize to first child");
    data.layers[1].common.flags[1] = 1;
    d = Document(data);
    d.set_region_selection(full_selection(8, 8));
    packet = d.copy_selection();
    check(packet->layers->size() == 2 && packet->layers->front().common.flags[2] &&
              !packet->layers->back().common.flags[2],
          "root preserves source order while normalizing selection to first clone");
}
void tail_and_rejects() {
    auto data = fixture();
    auto v = decode_cel(retas_test::vector_line_fixture(32, 0x22100000, 0x21120001)).layers[0];
    v.common.flags[2] = 0;
    data.layers.push_back(v);
    Document expected(data), d(data);
    auto s = rectangle_selection({1, 1, 4, 4});
    expected.set_region_selection(s);
    d.set_region_selection(s);
    expected.refresh_vector_indications(0);
    auto packet = d.copy_selection();
    check(packet && modal_detail::data_same(d.data, expected.data) &&
              d.vector_indication_active == expected.vector_indication_active,
          "no-live COPY runs one native refresh on original uncut artwork");
    data.layers[0].common.runtime_operable = false;
    d = Document(data);
    expected = Document(data);
    d.set_region_selection(s);
    expected.set_region_selection(s);
    expected.refresh_vector_indications(0);
    packet = d.copy_selection();
    check(packet && !packet->layers && modal_detail::data_same(d.data, expected.data) &&
              d.vector_indication_active == expected.vector_indication_active,
          "empty worker still runs its indication tail");
    for (int kind = 0; kind < 6; ++kind) {
        auto q = fixture();
        if (kind == 0) {
            auto unsupported = q.layers[0];
            unsupported.family = 0x21200000;
            q.layers.push_back(unsupported);
        }
        if (kind == 1)
            q.layers[0].specific = {1};
        if (kind == 2)
            q.layers[0].planes[0].common.width = 9;
        if (kind == 3)
            q.layers[0].planes[0].raster->tiles[{0, 0}] = std::make_shared<Bytes>(2);
        if (kind == 4)
            q.layers[0].planes[0].suffix = {1};
        if (kind == 5) {
            Writer w;
            w.section({});
            w.u8(1);
            q.layers[0].planes[0].specific = w.data;
        }
        Document e(q);
        e.set_region_selection(full_selection(8, 8));
        const auto before = e.data;
        const auto generation = e.state_generation();
        rejects([&] { e.copy_selection(); },
                "unsupported later source or malformed canonical header rejects whole COPY");
        check(modal_detail::data_same(e.data, before) && e.state_generation() == generation && !e.can_undo() &&
                  !e.modified(),
              "rejection cannot publish a partial packet or indication tail");
    }
}
void live_and_consumer() {
    auto data = fixture(16, 12);
    data.active_plane()->raster->set_pixel(2, 2, Pixel::rgba8(220, 20, 30));
    Document d(data);
    d.set_region_selection(rectangle_selection({1, 1, 4, 3}));
    check(d.begin_floating_selection_move("move"), "fixture creates live local raster holder");
    d.move_floating_selection(5, -7);
    const auto live = d.floating_selection();
    const auto before = d.data;
    const auto selected = d.region_selection;
    const auto generation = d.state_generation();
    auto packet = d.copy_selection();
    check(packet && packet->source_is_current_document && packet->tight_bounds == live->tight_bounds &&
              packet->capture_frame == live->capture_frame &&
              packet->layers->front().common.x == live->layers->front().common.x,
          "live COPY exports raw frames/owner placement without applying delta");
    check(d.floating_selection() == live && d.region_selection == selected && d.state_generation() == generation &&
              modal_detail::data_same(d.data, before),
          "live COPY does not settle, refresh, replace live pointer or change document clocks");
    auto imported = prepare_plain_paste(make_document(24, 24), *packet);
    check(imported.floating && !imported.floating->same_document_source && !imported.floating->sources &&
              !imported.floating->target && imported.floating->delta == std::array<int, 2>{},
          "COPY packet has a concrete explicitly foreign plain-paste consumer");
    Document target(make_document(24, 24));
    check(target.paste_foreign_floating(*imported.floating, "paste"), "imported COPY payload enters Document paste");
    const auto foreign = target.floating_selection();
    auto copy = target.copy_selection();
    check(copy && !copy->source_is_current_document && target.floating_selection() == foreign,
          "producer-relative provenance remains foreign for imported live content");
    target.finalize_floating_selection();
    check(target.data.layers.size() == 2 &&
              target.data.layers.back().planes[0].raster->pixel(2, 2) == Pixel::rgba8(220, 20, 30),
          "COPY to foreign paste to finalization transfers real pixels");
    auto mutable_layers = std::make_shared<std::vector<Layer>>(*foreign->layers);
    auto& owner = mutable_layers->front();
    owner.common.opacity_mode = 5;
    owner.common.field_14 = 7;
    owner.common.position = {Length{3, 1, 144}, Length{4, 2, 144}};
    owner.common.flags[1] = 0;
    owner.planes[0].common.flags[1] = 0;
    owner.planes[0].common.field_14 = 9;
    auto other = owner.planes[0];
    other.common.runtime_identity = next_element_identity();
    owner.planes.push_back(other);
    FloatingSelection exported = *foreign;
    exported.layers = mutable_layers;
    Document hidden(make_document(24, 24));
    hidden.paste_foreign_floating(exported, "hidden");
    const auto original = hidden.floating_selection();
    copy = hidden.copy_selection();
    check(
        copy->layers->front().planes.size() == 2 && copy->layers->front().common.opacity_mode == 5 &&
            copy->layers->front().common.position == original->layers->front().common.position &&
            copy->layers->front().common.field_14 == -1 && copy->layers->front().planes[0].common.field_14 == -1,
        "live full clone retains typed positions/mode and all hidden children, while field14 remains constructor default");
    check(copy->layers->front().planes[0].raster->tiles.begin()->second !=
              original->layers->front().planes[0].raster->tiles.begin()->second,
          "live export backing is physically independent of live payload");
}
void failures() {
    auto source = fixture();
    source.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(1, 2, 3));
    Document d(source);
    d.select_region(full_selection(8, 8), "selection history");
    d.undo();
    d.set_region_selection(full_selection(8, 8));
    check(d.can_redo(), "fixture retains an existing Redo branch");
    const auto before = d.data;
    const auto generation = d.state_generation();
    std::stop_source early;
    early.request_stop();
    rejects([&] { d.copy_selection(early.get_token()); }, "early COPY cancellation rejects");
    check(d.can_redo() && !d.can_undo() && d.state_generation() == generation,
          "cancel preserves existing history clocks and Redo");
    bool succeeded{};
    int rejected{};
    for (int n = 0; n < 160 && !succeeded; ++n) {
        fail_after = n;
        try {
            auto p = d.copy_selection();
            fail_after = -1;
            succeeded = bool(p);
        } catch (const std::bad_alloc&) {
            fail_after = -1;
            ++rejected;
            check(modal_detail::data_same(d.data, before) && d.can_redo() && !d.can_undo() &&
                      d.state_generation() == generation,
                  "allocation failure preserves source, indication tail and history");
        }
    }
    check(succeeded && rejected > 12 && d.can_redo() && !d.can_undo(),
          "real allocator failure sweep reaches successful no-history COPY");
    for (int kind = 0; kind < 4; ++kind) {
        d = Document(source);
        d.set_region_selection(full_selection(8, 8));
        const auto old = d.state_generation();
        std::stop_source late;
        hook_size = source.active_plane()->raster->tile_bytes();
        skip = 1;
        fired = false;
        change_kind = kind;
        changed = kind ? &d : nullptr;
        cancelled = kind ? nullptr : &late;
        rejects([&] { d.copy_selection(late.get_token()); },
                "actual final payload allocation rejects stop or reentrant source/selection/preference delivery");
        hook_size = 0;
        changed = nullptr;
        cancelled = nullptr;
        check(fired && !d.can_undo() &&
                  (kind == 0   ? late.stop_requested()
                   : kind == 1 ? d.region_selection.bounds == Rect{4, 5, 1, 1}
                   : kind == 2 ? d.application_vector_selection_flags == 0x320
                               : d.data.active_plane()->raster->tiles.at({0, 0})->back() == 91),
              "COPY preserves newer delivered state instead of swapping its prepared candidate");
        if (kind == 0)
            check(d.state_generation() == old, "late cancellation does not advance publication clock");
    }
    const auto wire = encode_cel(source);
    d = Document(decode_cel(wire));
    d.set_region_selection(full_selection(8, 8));
    const auto original = d.data.original;
    const auto content = d.data.original_content;
    check(d.can_save_exact(), "loaded canonical source starts eligible for ExactRaw");
    auto p = d.copy_selection();
    check(p && d.can_save_exact() && d.data.original == original && d.data.original_content == content &&
              encode_cel(d.data, SavePolicy::ExactRaw, d.can_save_exact()) == wire,
          "COPY preserves original archive identities and actual ExactRaw bytes");
}
void mixed_dpi_and_limits() {
    for (double dpi : {288., 72.}) {
        auto data = fixture();
        auto& plane = *data.active_plane();
        plane.common.resolution = dpi;
        plane.raster->resolution = dpi;
        plane.raster->set_pixel(0, 0, Pixel::rgba8(4, 5, 6));
        plane.raster->set_pixel(2, 2, Pixel::rgba8(20, 30, 40));
        plane.raster->set_pixel(4, 4, Pixel::rgba8(70, 80, 90));
        const auto before = *plane.raster;
        Document d(data);
        auto mask = std::make_shared<BinaryMask>(8, 8);
        mask->set(1, 1);
        d.set_region_selection({SelectionLayerState::Mask, {1, 1, 2, 2}, {}, mask, {8, 8}});
        auto p = d.copy_selection();
        check(dpi == 288 ? pixels(*p).pixel(2, 2) == Pixel::rgba8(20, 30, 40) && pixels(*p).pixel(4, 4) == Pixel{}
                         : pixels(*p).pixel(0, 0) == Pixel::rgba8(4, 5, 6),
              "mixed child DPI follows native integer mask scale including downscale transfer skip");
        check(pixels(*p).resolution == dpi && modal_detail::raster_same(*d.data.active_plane()->raster, before),
              "mixed DPI keeps actual offscreen metadata and never writes source");
    }
    auto data = fixture();
    data.active_plane()->raster->set_pixel(1, 1, Pixel::rgba8(1, 2, 3));
    const auto selected = full_selection(8, 8);
    Raster measure(8, 8);
    auto backing = std::make_shared<Bytes>(measure.tile_bytes());
    measure.tiles.emplace(TileCoord{0, 0}, backing);
    const auto map_node = last_allocation;
    std::uint64_t bytes = modal_detail::max_bytes - 95, work{};
    watch_node = map_node;
    node_allocations = 0;
    rejects(
        [&] {
            selection_copy_detail::raster_payload(data.layers[0], *data.active_plane(), selected, {8, 8}, bytes, work,
                                                  {});
        },
        "seeded FullPlane metadata cap rejects before cloning source map");
    watch_node = 0;
    check(node_allocations == 0 && bytes == modal_detail::max_bytes - 95 && work == 0,
          "map metadata admission precedes allocation and failure leaves private ledger unchanged");
    FloatingSelection live;
    live.kind = FloatingKind::General;
    live.layers = std::make_shared<const std::vector<Layer>>(data.layers);
    const auto metadata = sizeof(SelectionCopyPacket) + sizeof(std::vector<Layer>) + sizeof(Layer) +
                          data.layers[0].common.name.size() + sizeof(Plane) + data.active_plane()->common.name.size();
    bytes = modal_detail::max_bytes - metadata - 95;
    work = 0;
    watch_node = map_node;
    node_allocations = 0;
    rejects([&] { selection_copy_detail::live(live, false, bytes, work, {}); },
            "seeded live storage cap rejects before payload map allocation");
    watch_node = 0;
    check(node_allocations == 0, "live metadata is reserved before copying tile-map nodes");
    bytes = 0;
    work = modal_detail::max_work;
    rejects(
        [&] {
            selection_copy_detail::raster_payload(data.layers[0], *data.active_plane(), selected, {8, 8}, bytes, work,
                                                  {});
        },
        "seeded physical COPY work cap rejects before copying bytes");
    for (int kind : {0, 4}) {
        Document d(data);
        d.set_region_selection(rectangle_selection({1, 1, 3, 3}));
        d.begin_floating_selection_move("live cancel");
        const auto original = d.floating_selection();
        const auto generation = d.state_generation();
        std::stop_source late;
        hook_size = data.active_plane()->raster->tile_bytes();
        skip = 2;
        fired = false;
        change_kind = kind;
        changed = kind ? &d : nullptr;
        cancelled = kind ? nullptr : &late;
        rejects([&] { d.copy_selection(late.get_token()); },
                "late live payload copy rejects stop and unversioned live byte replacement");
        hook_size = 0;
        changed = nullptr;
        cancelled = nullptr;
        check(fired && d.floating_selection() == original && d.state_generation() == generation &&
                  (kind == 0 ? late.stop_requested()
                             : original->layers->front().planes[0].raster->tiles.begin()->second->back() == 91),
              "live COPY retains source identity/clocks and newer mutable payload bytes on failure");
    }
}
}  // namespace
void* operator new(std::size_t n) {
    last_allocation = n;
    if (watch_node && n == watch_node)
        ++node_allocations;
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
            if (changed) {
                if (change_kind == 1)
                    changed->set_region_selection(rectangle_selection({4, 5, 1, 1}));
                else if (change_kind == 2)
                    changed->application_vector_selection_flags = 0x320;
                else if (change_kind == 4)
                    changed->floating_selection()->layers->front().planes[0].raster->tiles.begin()->second->back() = 91;
                else
                    changed->data.active_plane()->raster->tiles.at({0, 0})->back() = 91;
            }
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
        query();
        seven_depths();
        physical_and_modes();
        metadata_and_targets();
        tail_and_rejects();
        live_and_consumer();
        failures();
        mixed_dpi_and_limits();
        std::cout << checks << " selection COPY checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        fail_after = -1;
        hook_size = 0;
        std::cerr << "after " << checks << ": " << e.what() << '\n';
        return 1;
    }
}
