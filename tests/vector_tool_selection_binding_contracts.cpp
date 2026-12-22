#include "vector_load_expectations.hpp"
#include "retas/vector_tool_selection.hpp"
#include "../src/vector/vector_tool_selection_binding.hpp"
#include "retas/fill.hpp"
#include <iostream>
#include <cstdlib>
using namespace retas;
using namespace retas::vector_selection_detail;
using vector_boundary_detail::Integrator;
namespace {
long cancel_after = -1;
std::stop_source* allocation_stop{};
int checks{};
void check(bool v, const char* why) {
    ++checks;
    if (!v)
        throw std::runtime_error(why);
}
template <class F> void reject(F&& f, const char* why) {
    bool caught{};
    try {
        f();
    } catch (const std::exception&) {
        caught = true;
    }
    check(caught, why);
}
constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull;
struct Packet {
    VectorPaintArchive a;
    Layer owner;
};
Plane plane(std::vector<int> faces = {}) {
    Plane p;
    p.family = 0x22100001;
    p.common.resolution = 2304;
    p.common.depth = 0;
    p.common.flags[2] = 1;
    Writer w;
    w.i32(int(faces.size()));
    for (int id : faces)
        w.i32(id);
    w.i32(0);
    w.i32(0);
    p.specific = w.data;
    return p;
}
Packet empty(int depth = 32, unsigned family = 0x21200000) {
    Packet p;
    p.owner.family = family;
    p.owner.common.width = p.owner.common.height = 16;
    p.owner.common.depth = depth;
    p.owner.common.resolution = 144;
    p.owner.common.flags[2] = 1;
    p.owner.planes = {plane()};
    p.a.base.high_water.fill(-1);
    p.a.face_high_water.fill(-1);
    p.a.face_high_water[1] = 0;
    p.a.border.common.resolution = 2304;
    p.a.border.common.depth = 0;
    VectorArchiveRegion r;
    r.outer.region = 0;
    p.a.regions = {{0, r, {}}};
    p.a.border.regions = {0};
    return p;
}
Packet rectangle(Rect r, std::uint64_t color, int depth = 32) {
    auto p = empty(depth);
    auto& a = p.a;
    const std::array<VectorFaceVertex, 4> v{{{r.x * 16, r.y * 16},
                                             {(r.x + r.width) * 16, r.y * 16},
                                             {(r.x + r.width) * 16, (r.y + r.height) * 16},
                                             {r.x * 16, (r.y + r.height) * 16}}};
    for (int i = 0; i < 4; ++i) {
        a.base.vertices.push_back({i, {v[i].x, v[i].y, {(i + 3) % 4, i}}, {}});
        const auto z = v[(i + 1) % 4];
        a.base.subcurves.push_back({i, {i, (i + 1) % 4, (v[i].x + z.x) / 2, (v[i].y + z.y) / 2, 0, {}}, {}});
        a.border.vertices.push_back(i);
    }
    VectorModelCurve mc;
    mc.flags = 3;
    mc.line = -1;
    mc.subcurves = {0, 1, 2, 3};
    mc.target_kinds = {0, 1};
    mc.targets = {0, 1};
    mc.crosspoints = {-1, -1};
    mc.scalars = {v[0].x, v[0].y, v[2].x + 1, v[2].y + 1, 0, 0, 0, 0};
    a.base.models = {{0, mc, {}}};
    a.border.models = {0};
    a.base.high_water = {3, -1, 3, 0, -1, -1};
    VectorArchiveRegion pos;
    pos.outer.region = 1;
    pos.outer.members = {{0, 1}};
    pos.outer.archived_bounds = {v[0].x, v[0].y, v[2].x + 1, v[2].y + 1};
    pos.faces = {0};
    a.regions.push_back({1, pos, {}});
    a.regions[0].value.holes = {0};
    VectorArchiveLoop back;
    back.region = 0;
    back.members = {{0, 0}};
    back.archived_bounds = pos.outer.archived_bounds;
    a.loops = {{0, back, {}}};
    a.faces = {{0, {1, 1, color, -1}, {}}};
    a.border.regions.push_back(1);
    a.face_high_water = {0, 1, 0, -1, -1, -1};
    p.owner.planes[0] = plane({0});
    return p;
}
struct Edit {
    Packet& p;
    std::uint64_t wire{4096}, nodes{}, refs{100}, storage{}, work{};
    vector_graph_detail::Editor e;
    Integrator c;
    explicit Edit(Packet& packet, std::stop_token stop = {})
        : p(packet),
          nodes(packet.a.base.vertices.size() + packet.a.base.subcurves.size() + packet.a.base.models.size() +
                packet.a.base.lines.size() + packet.a.regions.size() + packet.a.loops.size() + packet.a.faces.size()),
          e(p.a.base, &p.a, p.owner, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, storage, work, stop),
          c(e) {}
};
DocumentData document(Packet p) {
    auto data = make_document(p.owner.common.width, p.owner.common.height, 1);
    p.owner.specific = encode_vector_paint_archive(p.a);
    data.layers[0] = p.owner;
    return data;
}
Bytes full(const Packet& p) {
    return encode_cel(document(p));
}
void pixels(const Packet& p, Rect expected, std::uint64_t color) {
    auto d = document(p);
    const auto before = encode_cel(d);
    check(!d.has_unrendered_content(), "selection output is actual renderable stored owner");
    const auto rgba = d.composite(p.owner.common.depth);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            const auto value = rgba.pixel(x, y);
            const bool inside = x >= expected.x && x < expected.x + expected.width && y >= expected.y &&
                                y < expected.y + expected.height;
            const auto word = [&](unsigned shift) {
                return p.owner.common.depth == 64 ? std::uint16_t(color >> shift)
                                                  : std::uint16_t(((color >> (shift + 8)) & 255) * 257);
            };
            const Pixel wanted = inside ? Pixel{word(0), word(16), word(32), word(48)} : Pixel{};
            check(value == wanted, "full stored RGBA matches independent rectangle intersection");
        }
    check(encode_cel(d) == before, "render/projection retains complete CEL");
    auto reopened = decode_cel(before);
    check(encode_cel(reopened) == retas_test::load_expectation::file(before) &&
              reopened.composite(p.owner.common.depth).pixel(4, 4) == rgba.pixel(4, 4),
          "complete CEL reopen retains output and canonical bytes");
}
void compare_output(const Packet& actual, const Packet& expected) {
    auto d = document(actual), ref = document(expected);
    const auto saved = encode_cel(d);
    check(!d.has_unrendered_content() && !ref.has_unrendered_content(),
          "bound sampled mask produces actual renderable stored owners");
    const auto rgba = d.composite(actual.owner.common.depth), reference = ref.composite(expected.owner.common.depth);
    auto reopened = decode_cel(saved);
    const auto replay = reopened.composite(actual.owner.common.depth);
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 16; ++x) {
            check(rgba.pixel(x, y) == reference.pixel(x, y),
                  "bound sampled-mask complete RGBA matches actual private native converter");
            check(replay.pixel(x, y) == rgba.pixel(x, y), "bound sampled-mask complete RGBA survives CEL reopen");
        }
    check(rgba.pixel(6, 6) == Pixel::rgba8(255, 0, 0) && rgba.pixel(1, 1) == Pixel{},
          "sampled mask has actual colored interior and transparent outside");
    check(encode_cel(d) == saved && encode_cel(reopened) == retas_test::load_expectation::file(saved) &&
              full(actual) == full(expected),
          "bound mask retains complete wire and canonical pipeline equivalence");
}

}  // namespace
int main() {
    try {
        CommonElement common;
        common.resolution = 144;
        common.width = common.height = 16;
        for (int depth : {32, 64})
            for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane,
                               SelectionLayerState::Rectangle, SelectionLayerState::Mask}) {
                auto source = rectangle({2, 2, 8, 8}, red, depth), target = empty(depth);
                const auto old = full(source);
                RegionSelection input = rectangle_selection({4, 4, 4, 4});
                input.state = state;
                if (state == SelectionLayerState::Mask) {
                    auto mask = std::make_shared<BinaryMask>(16, 16);
                    for (int y = 4; y < 12; ++y)
                        for (int x = 4; x < 12; ++x)
                            mask->set(x, y);
                    input.bounds = {4, 4, 8, 8};
                    input.mask = mask;
                    input.carrier_size = {16, 16};
                }
                const auto frozen = prepare_vector_tool_selection(input, common, 144);
                const auto shared = frozen;
                check(frozen.matches_source(input) && shared.matches_source(input),
                      "copyable public packet retains original selection identity");
                check(frozen.available() && frozen.bypass() == (int(state) < 2),
                      "public factory performs actual native state dispatch");
                auto changed = input;
                changed.origin[0]++;
                check(!frozen.matches_source(changed), "origin change invalidates capture");
                changed = input;
                changed.bounds.width++;
                check(!frozen.matches_source(changed), "bounds change invalidates capture");
                changed = input;
                changed.carrier_size[0]++;
                check(!frozen.matches_source(changed), "carrier metadata change invalidates capture");
                changed = input;
                changed.state = SelectionLayerState::VectorIndicated;
                check(!frozen.matches_source(changed), "native state change invalidates capture");
                Edit edit(target);
                const auto& native = reserve_vector_tool_selection(frozen, edit.storage, edit.work);
                check(edit.storage > 0 && edit.work > 0, "binding joins prepared costs to shared tool ledger");
                const auto wire = encode_vector_paint_archive(native.archive());
                transfer(edit.c, source.a, source.owner, native, {0, 0}, {{0, 0}});
                if (state != SelectionLayerState::Mask)
                    pixels(target, int(state) < 2 ? Rect{2, 2, 8, 8} : Rect{4, 4, 4, 4}, red);
                else {
                    auto reference = empty(depth);
                    Edit baseline(reference);
                    auto indication = prepare(input, common, 144, baseline.storage, {baseline.work, {}});
                    transfer(baseline.c, source.a, source.owner, indication, {0, 0}, {{0, 0}});
                    compare_output(target, reference);
                }
                check(full(source) == old && encode_vector_paint_archive(native.archive()) == wire,
                      "actual API consumer preserves frozen graph and generated source");
            }
        {
            auto mask = std::make_shared<BinaryMask>(512, 8);
            mask->set(4, 4);
            mask->materialize_block(1, 0);
            RegionSelection input = rectangle_selection({0, 0, 16, 8});
            input.state = SelectionLayerState::Mask;
            input.mask = mask;
            input.carrier_size = {512, 8};
            auto frozen = prepare_vector_tool_selection(input, common, 144);
            check(frozen.source_snapshot().mask != input.mask && frozen.source_snapshot().mask->test(4, 4) &&
                      frozen.source_snapshot().mask->block_present(1, 0),
                  "snapshot freezes actual bits and allocated-zero block ownership");
            mask->set(4, 4, false);
            mask->release_block(1, 0);
            check(frozen.source_snapshot().mask->test(4, 4) && frozen.source_snapshot().mask->block_present(1, 0),
                  "mutable alias cannot alter public deep snapshot");
            check(
                frozen.matches_source(input),
                "source identity check follows RegionSelection pointer identity rather than rescanning mutated backing");
            input.mask = std::make_shared<const BinaryMask>(*mask);
            check(!frozen.matches_source(input), "different carrier identity makes packet stale");
        }
        for (int depth : {32, 64})
            for (bool cached : {false, true}) {
                auto mask = std::make_shared<BinaryMask>(64, 64);
                for (int y = 16; y < 48; ++y)
                    for (int x = 16; x < 48; ++x)
                        mask->set(x, y);
                RegionSelection input;
                input.state = SelectionLayerState::Mask;
                input.bounds = {16, 16, 32, 32};
                input.mask = mask;
                input.carrier_size = {64, 64};
                auto prepared = prepare_vector_tool_selection(input, common, 576);
                std::uint64_t memory{}, work{};
                const auto& prepared_native = reserve_vector_tool_selection(prepared, memory, work);
                auto layer = prepared_native.owner();
                layer.specific = encode_vector_paint_archive(prepared_native.archive());
                layer.runtime_vector_high_water[0] = 127;
                auto original = layer.specific;
                RegionSelection indicated = input;
                indicated.state = SelectionLayerState::VectorIndicated;
                auto frozen = cached ? freeze_cached_vector_tool_selection(layer, {0, 0}, indicated) : prepared;
                mask->clear();
                layer.specific.clear();
                auto target = empty(depth), source = rectangle({2, 2, 8, 8}, red, depth);
                Edit edit(target);
                const auto& native = reserve_vector_tool_selection(frozen, edit.storage, edit.work);
                check(native.owner().planes.size() == 1 && native.archive().base.lines.empty() &&
                          !native.selected_regions().empty(),
                      "actual4x/state4 packet owns native Paint-only geometry, not input-only carrier");
                if (cached)
                    check(native.owner().runtime_vector_high_water[0] == 127 && frozen.matches_source(indicated),
                          "cached factory preserves actual sparse H and state4 witness");
                transfer(edit.c, source.a, source.owner, native, {0, 0}, {{0, 0}});
                auto reference = empty(depth);
                Edit baseline(reference);
                transfer(baseline.c, source.a, source.owner, prepared_native, {0, 0}, {{0, 0}});
                compare_output(target, reference);
                check(!original.empty(), "cache fixture used actual typed stored owner bytes");
            }
        {
            auto frozen = prepare_vector_tool_selection(rectangle_selection({0, 0, 0, 4}), common, 144);
            check(!frozen.available(), "public zero-rectangle conversion is native unavailable");
            auto source = rectangle({2, 2, 8, 8}, red), target = empty();
            const auto before = full(target);
            Edit e(target);
            const auto& native = reserve_vector_tool_selection(frozen, e.storage, e.work);
            auto result = transfer(e.c, source.a, source.owner, native, {0, 0}, {{0, 0}});
            check(!result.storage_changed && full(target) == before, "unavailable bound packet skips target writes");
        }
        {
            auto packet = empty(1, 0x20800000);
            packet.owner.specific = encode_vector_paint_archive(packet.a);
            RegionSelection state4;
            state4.state = SelectionLayerState::VectorIndicated;
            const auto before = packet.owner.specific;
            auto frozen = freeze_cached_vector_tool_selection(packet.owner, {-3, 4}, state4);
            check(frozen.available() && !frozen.bypass(), "actual empty state4 remains available");
            std::uint64_t storage{}, work{};
            const auto& native = reserve_vector_tool_selection(frozen, storage, work);
            check(native.origin() == std::array<int, 2>{-3, 4} && packet.owner.specific == before,
                  "explicit cache origin retained without altering cache input");
            reject([&] { prepare_vector_tool_selection(state4, common, 144); },
                   "state4 prepare cannot re-trace mask instead of cached graph");
            reject(
                [&] { freeze_cached_vector_tool_selection(packet.owner, {0, 0}, rectangle_selection({0, 0, 1, 1})); },
                "cached entry requires explicit state4 source snapshot");
            packet.owner.family = 0x21200000;
            reject([&] { freeze_cached_vector_tool_selection(packet.owner, {0, 0}, state4); }, "non208 cache rejects");
        }
        {
            auto frozen = prepare_vector_tool_selection(rectangle_selection({4, 4, 4, 4}), common, 144);
            std::uint64_t storage = std::uint64_t(PTRDIFF_MAX), work = 17;
            reject([&] { reserve_vector_tool_selection(frozen, storage, work); },
                   "aggregate storage exhaustion rejects binding");
            check(storage == std::uint64_t(PTRDIFF_MAX) && work == 17,
                  "storage rejection leaves both shared counters unchanged");
            storage = 19;
            work = UINT64_MAX;
            reject([&] { reserve_vector_tool_selection(frozen, storage, work); },
                   "aggregate work exhaustion rejects binding");
            check(storage == 19 && work == UINT64_MAX, "work rejection leaves both counters unchanged");
            std::stop_source stopped;
            stopped.request_stop();
            storage = 23;
            work = 29;
            reject([&] { reserve_vector_tool_selection(frozen, storage, work, stopped.get_token()); },
                   "cancelled consumption rejects before ledger publication");
            check(storage == 23 && work == 29, "cancelled reservation leaves both counters unchanged");
            reject(
                [&] {
                    prepare_vector_tool_selection(rectangle_selection({4, 4, 4, 4}), common, 144, stopped.get_token());
                },
                "factory observes cancellation before allocation");
        }
        {
            auto large = common;
            large.suffix.resize(8 * 1024 * 1024 + 1);
            auto packet = prepare_vector_tool_selection(rectangle_selection({1, 1, 2, 2}), large, 144);
            std::uint64_t storage{}, work{};
            reserve_vector_tool_selection(packet, storage, work);
            check(storage >= large.suffix.size(), "selection retains the complete Common suffix");
            RegionSelection mask;
            mask.state = SelectionLayerState::Mask;
            reject([&] { prepare_vector_tool_selection(mask, common, 144); },
                   "missing mask cannot produce an input-only placeholder packet");
            auto cache = empty(1, 0x20800000);
            cache.owner.specific.resize(8 * 1024 * 1024 + 1);
            RegionSelection indicated;
            indicated.state = SelectionLayerState::VectorIndicated;
            reject([&] { freeze_cached_vector_tool_selection(cache.owner, {0, 0}, indicated); },
                   "malformed cached archive cannot supply an indication");
        }
        {
            auto input = rectangle_selection({4, 4, 4, 4});
            auto frozen = prepare_vector_tool_selection(input, common, 144);
            auto original = rectangle({0, 0, 12, 12}, blue, 64), candidate = original,
                 source = rectangle({2, 2, 8, 8}, red, 64);
            Document doc(document(original));
            doc.set_region_selection(input);
            Edit edit(candidate);
            const auto& native = reserve_vector_tool_selection(frozen, edit.storage, edit.work);
            transfer(edit.c, source.a, source.owner, native, {0, 0}, {{0, 0}});
            const auto next = full(candidate), old = encode_cel(doc.data);
            doc.transact(
                "bound selection output", [&](DocumentData& data) { data = document(candidate); },
                HistorySelection::PreserveCurrent);
            check(doc.region_selection == input && encode_cel(doc.data) == next,
                  "API consumer publishes once without changing selection");
            doc.undo();
            check(encode_cel(doc.data) == old && doc.region_selection == input,
                  "consumer Undo preserves artwork bytes and selection");
            doc.redo();
            check(encode_cel(doc.data) == next && doc.region_selection == input,
                  "consumer Redo replays complete bound output");
        }
        {
            Document doc(document(rectangle({0, 0, 12, 12}, blue)));
            doc.set_region_selection(rectangle_selection({4, 4, 8, 8}));
            doc.commit(doc.data, "existing", HistorySelection::PreserveCurrent);
            doc.undo();
            const auto original = encode_cel(doc.data);
            const auto selection = doc.region_selection;
            std::stop_source stop;
            bool cancelled{};
            allocation_stop = &stop;
            cancel_after = 5;
            try {
                prepare_vector_tool_selection(selection, common, 144, stop.get_token());
            } catch (const std::runtime_error&) {
                cancelled = stop.stop_requested();
            }
            cancel_after = -1;
            allocation_stop = nullptr;
            check(cancelled, "in-flight factory allocation cancellation is observed before returning packet");
            check(encode_cel(doc.data) == original && doc.region_selection == selection && doc.can_redo() &&
                      !doc.can_undo(),
                  "in-flight binding factory cancellation preserves artwork selection and redo");
        }
        {
            auto frozen = prepare_vector_tool_selection(rectangle_selection({4, 4, 4, 4}), common, 144);
            std::uint64_t bytes{}, units{};
            reserve_vector_tool_selection(frozen, bytes, units);
            std::uint64_t storage = std::uint64_t(PTRDIFF_MAX) - bytes, work = UINT64_MAX - units;
            reserve_vector_tool_selection(frozen, storage, work);
            check(storage == std::uint64_t(PTRDIFF_MAX) && work == UINT64_MAX,
                  "exact residual preparation budget accepts without duplicated factory work");
            storage = std::uint64_t(PTRDIFF_MAX) - bytes + 1;
            work = 0;
            const auto before = storage;
            reject([&] { reserve_vector_tool_selection(frozen, storage, work); },
                   "one-less residual storage rejects binding");
            check(storage == before && work == 0, "near-bound budget rejection remains atomic");
            std::uint64_t alias = 7;
            reject([&] { reserve_vector_tool_selection(frozen, alias, alias); },
                   "aliased storage/work counters cannot undercount preparation");
            check(alias == 7, "invalid ledger alias remains unchanged");
        }
        {
            auto packet = rectangle({2, 2, 8, 8}, red, 1);
            packet.owner.family = 0x20800000;
            packet.owner.specific = encode_vector_paint_archive(packet.a);
            RegionSelection indicated;
            indicated.state = SelectionLayerState::VectorIndicated;
            reject([&] { freeze_cached_vector_tool_selection(packet.owner, {0, 0}, indicated); },
                   "cached binding validates actual black indication material");
        }
        std::cout << checks << " vector selection binding checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "binding contract after " << checks << " checks: " << e.what() << "\n";
        return 1;
    }
}

void* operator new(std::size_t n) {
    if (cancel_after >= 0 && cancel_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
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
