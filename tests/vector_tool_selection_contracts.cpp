#include "vector_load_expectations.hpp"
#include "../src/vector/vector_tool_selection.hpp"
#include "retas/fill.hpp"
#include "retas/vector_color_metadata.hpp"
#include <cstdlib>
#include <iostream>
using namespace retas;
using namespace retas::vector_selection_detail;
using vector_boundary_detail::Integrator;
namespace {
int checks{};
void check(bool v, const char* reason) {
    ++checks;
    if (!v)
        throw std::runtime_error(reason);
}
long cancel_after = -1;
std::stop_source* allocation_stop{};
bool forbid_large{}, large_attempted{};
template <class F> void reject(F&& f, const char* reason) {
    bool caught{};
    try {
        f();
    } catch (const std::exception&) {
        caught = true;
    }
    check(caught, reason);
}
constexpr std::uint64_t red = 0xffff00000000ffffull, blue = 0xffffffff00000000ull, black = 0xffff000000000000ull;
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
}  // namespace
int main() {
    try {
        CommonElement common;
        common.resolution = 144;
        common.width = common.height = 16;
        for (int depth : {32, 64})
            for (unsigned family : {0x21200000u, 0x20800000u})
                for (Rect selected :
                     std::array<Rect, 4>{{{4, 0, 8, 12}, {0, 0, 16, 16}, {4, 4, 2, 2}, {12, 12, 2, 2}}}) {
                    auto source = rectangle({2, 2, 8, 8}, red, depth), target = empty(depth, family);
                    const auto old_source = full(source);
                    Edit edit(target);
                    auto selection = prepare(rectangle_selection(selected), common, 144, edit.storage, {edit.work, {}});
                    const auto cache_wire = encode_vector_paint_archive(selection.archive());
                    auto result = transfer(edit.c, source.a, source.owner, selection, {0, 0}, {{0, 0}});
                    const int l = std::max(2, selected.x), t = std::max(2, selected.y),
                              r = std::min(10, selected.x + selected.width),
                              b = std::min(10, selected.y + selected.height);
                    pixels(target, l < r && t < b ? Rect{l, t, r - l, b - t} : Rect{}, red);
                    check(result.storage_changed, "selection native copy publishes topology even unpainted partition");
                    check(full(source) == old_source && encode_vector_paint_archive(selection.archive()) == cache_wire,
                          "both original generated scratch and cached source remain immutable");
                    check(!result.prepass_regions.empty(),
                          "native selected-copy invokes nonnull materializer collector");
                }
        {
            auto target = empty(), generated = rectangle({2, 2, 8, 8}, red);
            Edit e(target);
            auto selected = prepare(rectangle_selection({-1, -2, 4, 5}, {5, 6}), common, 144, e.storage, {e.work, {}});
            check(selected.archive().base.vertices[0].value.x == -16 &&
                      selected.archive().base.vertices[0].value.y == -32,
                  "state2 rectangle is not clamped to raster frame");
            auto r = transfer(e.c, generated.a, generated.owner, selected, {2, 3}, {{0, 0}});
            pixels(target, {2, 2, 4, 4}, red);
            check(r.first_copy_dirty.left == 32 && r.first_copy_dirty.top == 16,
                  "raw origin translation uses16 times cached-minus-generated owner");
        }
        {
            auto source = rectangle({2, 2, 8, 8}, red), target = empty();
            Edit e(target);
            auto cache = rectangle({4, 4, 2, 2}, black);
            cache.owner.family = 0x20800000;
            cache.owner.common.depth = 1;
            auto cached = freeze_cache(cache.a, cache.owner, {0, 0}, e.storage, {e.work, {}});
            cache.a.base.vertices[0].value.x = 999;
            RegionSelection misleading;
            misleading.state = SelectionLayerState::VectorIndicated;
            misleading.bounds = {0, 0, 16, 16};
            reject([&] { (void)prepare(misleading, common, 144, e.storage, {e.work, {}}); },
                   "state4 cannot substitute a re-traced mask or projected rectangle");
            transfer(e.c, source.a, source.owner, cached, {0, 0}, {{0, 0}});
            pixels(target, {4, 4, 2, 2}, red);
            check(cached.archive().base.vertices[0].value.x == 64,
                  "cached carrier owns deep immutable geometry independent of external edits");
        }
        {
            std::uint64_t storage{}, work{};
            auto prepared = prepare(rectangle_selection({2, 3, 4, 5}), common, 144, storage, {work, {}});
            Layer stored = prepared.owner();
            stored.specific = encode_vector_paint_archive(prepared.archive());
            auto decoded = decode_vector_paint_archive(stored);
            check(decoded.faces[0].value.material == 0, "solid cached Face codec has no material field");
            auto frozen = freeze_cache(decoded, stored, {4, -3}, storage, {work, {}});
            check(frozen.selected_regions() == std::vector<int>{1} &&
                      encode_vector_paint_archive(frozen.archive()) == stored.specific,
                  "actual saved cached208 packet freezes without consulting inactive material");
        }
        for (int depth : {32, 64}) {
            auto source = rectangle({1, 1, 29, 21}, red, depth), target = empty(depth);
            source.owner.common.width = target.owner.common.width = 32;
            source.owner.common.height = target.owner.common.height = 24;
            Edit e(target);
            auto mask_common = common;
            mask_common.width = 32;
            mask_common.height = 24;
            auto bits = std::make_shared<BinaryMask>(128, 96);
            bits->materialize_block(0, 0);
            for (int y = 8; y < 84; ++y)
                for (int x = 12; x < 112; ++x)
                    if (!(x >= 28 && x < 92 && y >= 20 && y < 76))
                        bits->set(x, y);
            for (int y = 40; y < 64; ++y)
                for (int x = 52; x < 76; ++x)
                    bits->set(x, y);
            bits->set(124, 92);
            RegionSelection snapshot;
            snapshot.state = SelectionLayerState::Mask;
            snapshot.mask = bits;
            snapshot.bounds = {12, 8, 100, 76};
            snapshot.carrier_size = {128, 96};
            const auto before_extent = bits->extent({0, 0, 128, 96});
            auto selection = prepare(snapshot, mask_common, 576, e.storage, {e.work, {}});
            check(selection.owner().planes.size() == 1 && selection.owner().family == 0x20800000 &&
                      selection.archive().base.lines.empty(),
                  "actual4x mask produces only208Paint0 while borrowed LC is ephemeral");
            auto r = transfer(e.c, source.a, source.owner, selection, {0, 0}, {{0, 0}});
            auto d = document(target);
            check(!d.has_unrendered_content() && !r.prepass_regions.empty(),
                  "actual nested high-density mask consumes complete stored partitions");
            auto image = d.composite(depth);
            check(image.pixel(5, 12) == Pixel::rgba8(255, 0, 0) && image.pixel(10, 12) == Pixel{} &&
                      image.pixel(15, 13) == Pixel::rgba8(255, 0, 0) && image.pixel(31, 23) == Pixel{},
                  "mask hole/island/stray-bit clip samples use actual DPI ratio");
            const auto wire = encode_cel(d);
            auto reopened = decode_cel(wire);
            auto replay = reopened.composite(depth);
            for (int y = 0; y < 24; ++y)
                for (int x = 0; x < 32; ++x)
                    check(image.pixel(x, y) == replay.pixel(x, y), "all mask RGBA survives complete CEL replay");
            check(encode_cel(reopened) == retas_test::load_expectation::file(wire) &&
                      bits->extent({0, 0, 128, 96}) == before_extent && bits->test(124, 92) &&
                      bits->block_present(0, 0),
                  "source mask active bits and present-block ownership stay immutable");
            auto frozen = freeze_cache(selection.archive(), selection.owner(), {0, 0}, e.storage, {e.work, {}});
            auto again = empty(depth);
            again.owner.common.width = 32;
            again.owner.common.height = 24;
            Edit next(again);
            transfer(next.c, source.a, source.owner, frozen, {0, 0}, {{0, 0}});
            check(full(again) == full(target),
                  "state4 uses exact prepared geometry and sparse allocations without mask retrace");
        }
        for (int depth : {32, 64}) {
            auto original = rectangle({0, 0, 12, 12}, blue, depth), candidate = original,
                 generated = rectangle({2, 2, 8, 8}, red, depth);
            Document d(document(original));
            d.set_region_selection(rectangle_selection({4, 4, 4, 4}));
            const auto selection_snapshot = d.region_selection;
            const auto before = encode_cel(d.data);
            Edit e(candidate);
            auto frozen = prepare(selection_snapshot, common, 144, e.storage, {e.work, {}});
            const auto result = transfer(e.c, generated.a, generated.owner, frozen, {0, 0}, {{0, 0}});
            check(result.converter_dirty.left < result.converter_dirty.right,
                  "affected target converter dirty permits native history item");
            auto after = document(candidate);
            const auto image = after.composite(depth);
            for (int y = 0; y < 16; ++y)
                for (int x = 0; x < 16; ++x)
                    check(image.pixel(x, y) == (x >= 4 && x < 8 && y >= 4 && y < 8 ? Pixel::rgba8(255, 0, 0)
                                                : x < 12 && y < 12                 ? Pixel::rgba8(0, 0, 255)
                                                                                   : Pixel{}),
                          "selected red fill retains complete old blue material outside partition");
            d.transact("vector selection fill", [&](DocumentData& data) { data = after; });
            const auto saved = encode_cel(d.data);
            check(d.region_selection == selection_snapshot && d.can_undo(),
                  "private-stage publication preserves selection snapshot and adds content history");
            d.undo();
            check(encode_cel(d.data) == before && d.region_selection == selection_snapshot,
                  "Undo restores complete original CEL and selection");
            d.redo();
            check(encode_cel(d.data) == saved && d.region_selection == selection_snapshot,
                  "Redo restores complete partition graph and selection");
            const auto retained = saved;
            auto failed = candidate;
            Edit f(failed);
            f.work = UINT64_MAX;
            reject([&] { transfer(f.c, generated.a, generated.owner, frozen, {0, 0}, {{0, 0}}); },
                   "aggregate bridge work rejects private candidate before publication");
            check(encode_cel(d.data) == retained && d.can_undo(),
                  "failed private operation preserves artwork and existing history");
        }
        for (int depth : {32, 64})
            for (int kind : {2, 4}) {
                auto source = rectangle({2, 2, 8, 8}, blue, depth), target = empty(depth);
                source.a.faces[0].value.flags = kind;
                source.a.faces[0].value.material = 0;
                Writer refs;
                refs.i32(1);
                refs.i32(0);
                refs.i32(kind == 2 ? 1 : 0);
                if (kind == 2)
                    refs.i32(0);
                refs.i32(kind == 4 ? 1 : 0);
                if (kind == 4)
                    refs.i32(0);
                source.owner.planes[0].specific = refs.data;
                if (kind == 2) {
                    source.a.gradnodes = {{0, encode_vector_gradnode({blue, 0, {}}), {}},
                                          {1, encode_vector_gradnode({blue, 0x3f800000, {}}), {}}};
                    VectorArchiveGradation m;
                    m.flags = 1;
                    m.stops = {0, 1};
                    m.faces = {0};
                    m.start_x = 32;
                    m.start_y = 32;
                    m.end_x = 160;
                    m.end_y = 32;
                    m.minor_ratio_bits = 0x3f800000;
                    source.a.gradations = {{0, encode_vector_gradation(m), {}}};
                    source.a.face_high_water[3] = 1;
                    source.a.face_high_water[4] = 0;
                } else {
                    Raster raster(1, 1, 32, 144);
                    raster.set_pixel(0, 0, Pixel::rgba8(0, 0, 255));
                    VectorArchiveTexture m;
                    m.offscreen = encode_offscreen(raster);
                    m.flags = 1;
                    m.faces = {0};
                    m.scale_x_bits = m.scale_y_bits = 0x3f800000;
                    source.a.textures = {{0, encode_vector_texture(m), {}}};
                    source.a.face_high_water[5] = 0;
                }
                const auto before = full(source);
                Edit e(target);
                auto frozen = prepare(rectangle_selection({4, 4, 4, 4}), common, 144, e.storage, {e.work, {}});
                transfer(e.c, source.a, source.owner, frozen, {0, 0}, {{0, 0}});
                pixels(target, {4, 4, 4, 4}, blue);
                check(full(source) == before, "complete generated gradient/texture archive stays immutable");
                std::vector<int> faces;
                for (const auto& f : target.a.faces) {
                    check((f.value.flags & 15) == unsigned(kind) && f.value.material == 0,
                          "selected copy retains active typed material and actual cloned identity");
                    faces.push_back(f.index);
                }
                check((kind == 2 ? decode_vector_gradation(target.a.gradations[0].value).faces
                                 : decode_vector_texture(target.a.textures[0].value).faces) == faces,
                      "selected material clone preserves all Face inverse backrefs");
            }
        for (int depth : {32, 64}) {
            auto source = rectangle({2, 2, 8, 8}, 0x6789abcd34561234ull, depth), target = empty(depth);
            Edit e(target);
            auto frozen = prepare(rectangle_selection({4, 4, 4, 4}), common, 144, e.storage, {e.work, {}});
            transfer(e.c, source.a, source.owner, frozen, {0, 0}, {{0, 0}});
            pixels(target, {4, 4, 4, 4}, 0x6789abcd34561234ull);
        }
        {
            auto source = rectangle({2, 2, 8, 8}, red);
            for (bool masked : {false, true}) {
                auto target = empty();
                Edit e(target);
                RegionSelection snapshot = rectangle_selection({0, 0, 0, 8});
                if (masked) {
                    snapshot.state = SelectionLayerState::Mask;
                    snapshot.bounds = {0, 0, 16, 16};
                    snapshot.mask = std::make_shared<BinaryMask>(16, 16);
                }
                const auto before = full(target);
                auto frozen = prepare(snapshot, common, 144, e.storage, {e.work, {}});
                check(!frozen.available() && !frozen.bypass(),
                      "zero rectangle/empty active mask is unavailable native conversion");
                const auto result = transfer(e.c, source.a, source.owner, frozen, {0, 0}, {{0, 0}});
                check(!result.storage_changed && full(target) == before,
                      "NULL converted selection skips all target copy and H changes");
            }
            auto target = empty();
            Edit e(target);
            auto packet = empty(1, 0x20800000);
            auto cached = freeze_cache(packet.a, packet.owner, {0, 0}, e.storage, {e.work, {}});
            const auto before = full(target);
            const auto result = transfer(e.c, source.a, source.owner, cached, {0, 0}, {{0, 0}});
            check(
                cached.available() && cached.selected_regions().empty() && result.storage_changed &&
                    !result.prepass_regions.empty() && result.converter_dirty == VectorBounds{} &&
                    full(target) == before,
                "nonNULL cached-empty selection executes fresh exterior/prepass while final wire and history dirty stay empty");
        }
        {
            auto target = empty();
            Edit e(target);
            auto bypass = prepare(full_selection(1, 1), common, 0, e.storage, {e.work, {}});
            check(bypass.bypass(), "state1 bypasses vector selection getter");
            auto generated = rectangle({2, 2, 8, 8}, red);
            transfer(e.c, generated.a, generated.owner, bypass, {0, 0}, {{0, 0}});
            pixels(target, {2, 2, 8, 8}, red);
        }
        {
            auto p = rectangle({2, 2, 8, 8}, red);
            Edit e(p);
            std::vector<int> out{77, 77};
            (void)e.c.materialize_regions({1, 1}, &out);
            check(out == std::vector<int>({77, 77, 1}),
                  "nonnull collector deduplicates input and preserves existing output prefix");
        }
        {
            auto p = rectangle({2, 2, 6, 6}, red), source = rectangle({4, 4, 6, 6}, red);
            Edit e(p);
            auto affected = vector_boundary_detail::query_candidates(e.c, {64, 64, 161, 161});
            vector_boundary_detail::SourceCopySettings options;
            options.planes = {{0, 0}};
            auto copied = vector_boundary_detail::copy_source(e.c, source.a, source.owner, options);
            auto repair =
                vector_boundary_detail::run(e.e, vector_boundary_detail::source_pointer_ordered_models(copied),
                                            affected.models, affected.regions, e.c.line_planes(), e.c.face_planes());
            std::vector<int> pending;
            e.c.commit_regions(repair, copied.new_regions, affected.regions, false, nullptr, &pending);
            const auto original = pending;
            pending.insert(pending.end(), original.begin(), original.end());
            std::vector<int> collected{77};
            e.c.materialize_regions(pending, &collected);
            check(collected.size() == 3 && collected[0] == 77 && collected[1] == 0,
                  "native collector preserves exterior and deduplicated materialized survivor");
            check(std::ranges::find(original, collected[2]) == original.end(),
                  "materializer collector uses returned new Region identity rather than copied input seed");
            check(p.a.faces.size() == 1 && p.a.regions.size() == 2,
                  "related suppression dissolves all equal-colored partitions before collecting output");
            for (int id : std::span(collected).subspan(1))
                check(std::ranges::find(p.a.regions, id, &VectorPoolRecord<VectorArchiveRegion>::index) !=
                          p.a.regions.end(),
                      "every collected native returned pointer remains a live Region");
        }
        {
            std::uint64_t memory{}, work = UINT64_MAX;
            reject([&] { (void)prepare(rectangle_selection({0, 0, 8, 8}), common, 144, memory, {work, {}}); },
                   "preparation rejects aggregate work exhaustion");
            std::stop_source stop;
            stop.request_stop();
            work = 0;
            reject(
                [&] {
                    (void)prepare(rectangle_selection({0, 0, 8, 8}), common, 144, memory, {work, stop.get_token()});
                },
                "preparation polls cancellation before allocation");
            auto p = empty();
            const auto before = full(p);
            Edit e(p);
            auto selection = prepare(rectangle_selection({0, 0, 8, 8}), common, 144, e.storage, {e.work, {}});
            auto source = rectangle({2, 2, 8, 8}, red);
            reject([&] { transfer(e.c, source.a, source.owner, selection, {0, 0}, {{4, 0}}); },
                   "unsupported child map fails before target copy");
            check(full(p) == before, "failed admission preserves complete target CEL");
        }
        {
            auto packet = empty(1, 0x20800000);
            packet.owner.planes[0].specific.resize(2 * 1024 * 1024, 0xa5);
            std::uint64_t storage = std::uint64_t(PTRDIFF_MAX), work{};
            bool budget_error{};
            large_attempted = false;
            forbid_large = true;
            try {
                (void)freeze_cache(packet.a, packet.owner, {0, 0}, storage, {work, {}});
            } catch (const std::length_error&) {
                budget_error = true;
            } catch (const std::bad_alloc&) {
            }
            forbid_large = false;
            check(budget_error && !large_attempted,
                  "exhausted storage rejects cached opaque child tail BEFORE any large allocation");
        }
        {
            auto original = rectangle({0, 0, 12, 12}, blue, 64), candidate = original,
                 source = rectangle({2, 2, 8, 8}, red, 64);
            Document d(document(original));
            d.commit(d.data, "earlier item", HistorySelection::PreserveCurrent);
            d.undo();
            d.set_region_selection(rectangle_selection({4, 4, 4, 4}));
            const auto selection_snapshot = d.region_selection;
            const auto original_cel = encode_cel(d.data), source_cel = full(source);
            Edit e(candidate);
            auto frozen = prepare(selection_snapshot, common, 144, e.storage, {e.work, {}});
            const auto cache = encode_vector_paint_archive(frozen.archive());
            const auto start_work = e.work;
            std::stop_source stop;
            bool cancelled{};
            allocation_stop = &stop;
            cancel_after = 80;
            try {
                std::uint64_t wire = e.wire, nodes = e.nodes, refs = e.refs;
                vector_graph_detail::Editor active(candidate.a.base, &candidate.a, candidate.owner,
                                                   vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs, e.storage,
                                                   e.work, stop.get_token());
                Integrator target(active);
                (void)transfer(target, source.a, source.owner, frozen, {0, 0}, {{0, 0}});
            } catch (const std::runtime_error&) {
                cancelled = stop.stop_requested();
            }
            cancel_after = -1;
            allocation_stop = nullptr;
            check(cancelled && e.work > start_work,
                  "actual stop during candidate allocation is observed by native bridge Budget");
            check(encode_cel(d.data) == original_cel && d.region_selection == selection_snapshot && !d.can_undo() &&
                      d.can_redo(),
                  "in-flight failure preserves complete artwork, captured selection and redo history");
            check(full(source) == source_cel && encode_vector_paint_archive(frozen.archive()) == cache,
                  "in-flight cancellation preserves both immutable generated/cache sources");
        }
        {
            std::uint64_t storage{}, work{};
            auto extreme = common;
            extreme.resolution = std::numeric_limits<double>::max();
            reject([&] { (void)prepare(rectangle_selection({2, 2, 4, 4}), extreme, 144, storage, {work, {}}); },
                   "finite document DPI with overflowing native geometry product rejects before factory allocation");
            check(storage == 0, "geometry DPI overflow has no preparation allocation bill");
            auto packet = empty(1, 0x20800000);
            packet.owner.common.resolution = extreme.resolution;
            packet.a.border.common.resolution = packet.owner.planes[0].common.resolution =
                std::numeric_limits<double>::infinity();
            reject([&] { (void)freeze_cache(packet.a, packet.owner, {0, 0}, storage, {work, {}}); },
                   "cached nonfinite factory geometry density cannot pass Infinity-equality gate");
        }
        std::cout << "Vector tool selection contracts: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Selection failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
void* operator new(std::size_t n) {
    if (forbid_large && n >= 1024 * 1024) {
        large_attempted = true;
        throw std::bad_alloc();
    }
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
