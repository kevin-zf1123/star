#include "retas/capacity.hpp"
#include "../src/document/vector_paint_history.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_menu_pure_line_fixture.hpp"
#include <algorithm>
#include <iostream>
#include <limits>

namespace {
using namespace retas;
using namespace retas::vector_paint_history_detail;
std::size_t checks{};
void check(bool ok, const char* why) {
    ++checks;
    if (!ok)
        throw std::runtime_error(why);
}
template <class F> void rejects(F f, const char* why) {
    bool caught = false;
    try {
        f();
    } catch (const std::exception&) {
        caught = true;
    }
    check(caught, why);
}
template <class T> T& at(std::vector<VectorPoolRecord<T>>& p, int id) {
    const auto i = std::ranges::find(p, id, &VectorPoolRecord<T>::index);
    if (i == p.end())
        throw std::runtime_error("test expected a live ID");
    return i->value;
}
template <class T> const T& at(const std::vector<VectorPoolRecord<T>>& p, int id) {
    const auto i = std::ranges::find(p, id, &VectorPoolRecord<T>::index);
    if (i == p.end())
        throw std::runtime_error("test expected a live ID");
    return i->value;
}
struct Stroke {
    int line, model, seed, x;
};
Bytes refs(const std::vector<int>& ids) {
    Writer w;
    w.i32(int(ids.size()));
    for (int id : ids)
        w.i32(id);
    w.u8(0xc7);
    return w.data;
}
Layer strokes(std::initializer_list<Stroke> input) {
    Layer l;
    l.family = 0x21200000;
    l.common.width = 512;
    l.common.height = 32;
    l.common.depth = 32;
    l.common.resolution = 144;
    l.common.runtime_identity = 100;
    Plane p;
    p.family = 0x21110001;
    p.common.runtime_identity = 101;
    p.common.name = ascii("live plane");
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.base.header_suffix = {0xa7};
    a.outer_suffix = {0xbd};
    a.border.common.resolution = 2304;
    std::vector<int> order;
    for (auto s : input) {
        const int v = s.seed, sc = s.seed;
        const VectorBounds box{s.x, 0, s.x + 16, 16};
        a.base.vertices.push_back({v, {s.x, 0, {sc}}, {0x81}});
        a.base.vertices.push_back({v + 1, {s.x + 16, 16, {sc}}, {0x82}});
        a.base.scales.push_back({sc, {0x7fc01234, 0x80000000}, {0x83}});
        a.base.subcurves.push_back({sc, {v, v + 1, s.x + 8, 8, s.model, {sc}}, {0x84}});
        VectorModelCurve m;
        m.subcurves = {sc};
        m.flags = 0x43210001;
        m.line = s.line;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {s.x, 0, s.x + 16, 16, s.x - 2, -2, s.x + 18, 18};
        a.base.models.push_back({s.model, m, {0x85}});
        a.base.lines.push_back({s.line, {{{s.model, 7}}, 0x7fc12345, 0xfedcba9876543210, box}, {0x86}});
        a.border.vertices.insert(a.border.vertices.end(), {v, v + 1});
        a.border.models.push_back(s.model);
        order.push_back(s.line);
    }
    const auto high = [](const auto& pool) {
        int n = -1;
        for (const auto& r : pool)
            n = std::max(n, r.index);
        return n;
    };
    a.base.high_water = {high(a.base.vertices), high(a.base.scales), high(a.base.subcurves), high(a.base.models), -1,
                         high(a.base.lines)};
    p.specific = refs(order);
    l.planes.push_back(std::move(p));
    l.specific = encode_vector_paint_archive(a);
    return l;
}
std::vector<int> line_order(const Layer& l) {
    Reader r(l.planes[0].specific);
    const auto n = r.i32();
    std::vector<int> ids;
    for (int i = 0; i < n; ++i)
        ids.push_back(r.i32());
    return ids;
}
void windows_and_order() {
    auto before = strokes({{40, 20, 40, 0}, {7, 5, 10, 100}, {90, 30, 60, 200}});
    auto live = strokes({{40, 20, 40, 0}, {11, 8, 14, 100}, {90, 30, 60, 200}});
    auto live_graph = decode_vector_paint_archive(live);
    at(live_graph.base.lines, 40).color = 123;
    live_graph.base.lines[0].suffix = {0xee};
    at(live_graph.base.vertices, 40).x = -300;
    live.specific = encode_vector_paint_archive(live_graph);
    live.common.name = ascii("current owner");
    live.planes[0].common.opacity = 73;
    live.runtime_vector_high_water[5] = 1000;
    Budget bind_budget;
    const auto edit = Edit::bind(before, VectorBounds{100, 0, 116, 16}, bind_budget);
    check(edit->window() == VectorBounds{84, -16, 132, 32}, "raw window expands exactly16 each side");
    const auto original = live.specific;
    Budget undo_budget;
    const auto undo = edit->replay(live, undo_budget);
    auto restored = decode_vector_paint_archive(undo.layer);
    check(live.specific == original, "replay leaves receiver immutable");
    check(line_order(undo.layer) == std::vector<int>({40, 7, 90}),
          "partial restores complete LC order including window outsiders");
    check(at(restored.base.lines, 40).color == 123 && at(restored.base.vertices, 40).x == -300,
          "outside window typed content remains live");
    check(undo.layer.common.name == ascii("current owner") && undo.layer.planes[0].common.opacity == 73,
          "common properties remain live");
    check(std::ranges::find(restored.base.lines, 40, &VectorPoolRecord<VectorLine>::index)->suffix == Bytes{0xee} &&
              restored.outer_suffix == Bytes{0xbd},
          "receiver opaque suffixes remain live");
    check(at(restored.base.models, 5).flags == 1 && at(restored.base.scales, 10).scale_bits == 0x7fc01234 &&
              at(restored.base.scales, 10).parameter_bits == 0x80000000,
          "copy masks flags but preserves raw Scale bits");
    check(undo.layer.runtime_vector_high_water[5] == 1000 && restored.base.high_water[5] == 1000,
          "replay evolves receiver H instead of restoring snapshot H");
    check(restored.border.models == std::vector<int>({20, 30, 5}),
          "Border models append after surviving outside records");
    Budget redo_budget;
    const auto redo = undo.opposite->replay(undo.layer, redo_budget);
    check(line_order(redo.layer) == std::vector<int>({40, 11, 90}), "lazy opposite restores after LC order");
    check(redo.opposite->window() == edit->window(), "lazy opposite retains the same window without second inflation");
    check(at(decode_vector_paint_archive(redo.layer).base.models, 8).flags == 1,
          "redo replays typed snapshot without rerunning tools");
    Budget again_budget;
    const auto again = redo.opposite->replay(redo.layer, again_budget);
    check(line_order(again.layer) == line_order(undo.layer), "immutable item supports repeated direction changes");
    Budget zero_budget;
    check(Edit::bind(before, VectorBounds{}, zero_budget)->window() == VectorBounds{-16, -16, 16, 16},
          "present zero raw damage remains a partial window");
    Budget full_budget;
    check(!Edit::bind(before, std::nullopt, full_budget)->window(), "absent raw damage means full owner");
}
void full_and_residuals() {
    auto source = strokes({{7, 5, 10, 100}}), live = strokes({{7, 5, 10, 100}});
    auto a = decode_vector_paint_archive(source);
    a.base.vertices.push_back({99, {12, 34, {}}, {0xaa}});
    a.base.high_water[0] = 999;
    source.specific = encode_vector_paint_archive(a);
    auto b = decode_vector_paint_archive(live);
    b.base.vertices.push_back({99, {90, 80, {}}, {0xbb}});
    b.base.high_water[0] = 99;
    live.specific = encode_vector_paint_archive(b);
    Budget budget;
    const auto full = Edit::bind(source, std::nullopt, budget);
    const auto replay = full->replay(live, budget);
    auto r = decode_vector_paint_archive(replay.layer);
    check(at(r.base.vertices, 99).x == 90 && at(r.base.vertices, 99).y == 80,
          "full active orphan Vertex keeps live xy");
    check(r.base.vertices.back().suffix == Bytes{0xbb}, "full receiver record suffix is retained");
    check(r.base.high_water[0] == 99, "wire preallocation H999 is not installed as runtime H");
    // A self-loop calls endpoint(v,sc) twice. Each call removes one fresh
    // adjacency node, including duplicates, before SC/Vertex fixed-ID reuse.
    auto loop = strokes({{7, 5, 10, 100}});
    auto g = decode_vector_paint_archive(loop);
    g.base.vertices.erase(g.base.vertices.begin() + 1);
    at(g.base.vertices, 10).subcurves = {10, 10, -1};
    at(g.base.subcurves, 10).vertex_b = 10;
    g.border.vertices = {10};
    loop.specific = encode_vector_paint_archive(g);
    Budget loop_budget;
    const auto item = Edit::bind(loop, std::nullopt, loop_budget);
    const auto out = item->replay(loop, loop_budget);
    check(at(decode_vector_paint_archive(out.layer).base.vertices, 10).subcurves == std::vector<int>({10, 10, -1}),
          "self-loop duplicate and nullable adjacency are copied exactly");
}
void admission_and_atomicity() {
    auto source = strokes({{7, 5, 10, 100}});
    Budget budget;
    const auto item = Edit::bind(source, VectorBounds{100, 0, 116, 16}, budget);
    auto extra = strokes({{7, 5, 10, 100}, {90, 30, 60, 200}});
    const auto original = extra.specific;
    Budget extra_budget;
    rejects([&] { item->replay(extra, extra_budget); }, "partial order membership mismatch rejects");
    check(extra.specific == original, "order rejection preserves receiver");
    auto moved = source;
    moved.planes[0].common.runtime_identity = 999;
    Budget moved_budget;
    rejects([&] { item->replay(moved, moved_budget); }, "missing bound child identity rejects");
    Budget overflow;
    rejects([&] { Edit::bind(source, VectorBounds{INT32_MIN, 0, 0, 1}, overflow); },
            "window inflation checks signed overflow");
    std::stop_source stop;
    stop.request_stop();
    Budget cancelled{0, 0, stop.get_token()};
    rejects([&] { item->replay(source, cancelled); }, "cancelled replay rejects before publication");
    Budget limited;
    limited.bytes = retas::capacity::bytes;
    rejects([&] { item->replay(source, limited); }, "shared storage budget cannot reset during replay");
    Budget work;
    work.work = retas::capacity::counter;
    rejects([&] { item->replay(source, work); }, "shared work budget cannot reset during replay");
}
void paint_materials_and_external_ids() {
    for (int depth : {32, 64})
        for (bool partial : {false, true}) {
            auto data = decode_cel(pure_clear_research_v2::fixture(depth));
            auto source = data.layers[0], live = source;
            auto a = decode_vector_paint_archive(live);
            at(a.faces, 0).color = 42;
            auto grad = decode_vector_gradation(at(a.gradations, 0));
            grad.start_x = -999;
            at(a.gradations, 0) = encode_vector_gradation(grad);
            auto texture = decode_vector_texture(at(a.textures, 0));
            texture.metadata = ascii("receiver metadata");
            at(a.textures, 0) = encode_vector_texture(texture);
            live.specific = encode_vector_paint_archive(a);
            Budget budget;
            auto item =
                Edit::bind(source, partial ? std::optional<VectorBounds>{{90, 90, 110, 110}} : std::nullopt, budget);
            auto restored = item->replay(live, budget);
            auto g = decode_vector_paint_archive(restored.layer);
            check(at(g.faces, 0).color == 0xffff00000000ffffull,
                  "typed Face color restores without renderer/tool replay");
            const auto material = decode_vector_gradation(at(g.gradations, 0));
            check(material.start_x == 32 && material.minor_ratio_bits == 0x7fc12345 && material.flags == 1,
                  "typed Gradation preserves raw ratio and native low16 flags");
            check(decode_vector_gradnode(at(g.gradnodes, 1)).position_bits == 0x3f800000,
                  "GradNode stop chain restores by same IDs");
            const auto tex = decode_vector_texture(at(g.textures, 0));
            check(tex.metadata.empty() && tex.flags == 1, "retired Texture starts with empty RCString and low16 flags");
            Reader reader(tex.offscreen);
            const auto image = decode_offscreen(reader);
            check(image.tiles.size() == 1 && image.tiles.begin()->second->at(10000) == 0xab,
                  "Texture CopyAll retains full edge-block padding");
            check(tex.offscreen != decode_vector_texture(at(decode_vector_paint_archive(source).textures, 0)).offscreen,
                  "fresh image strips source archive suffixes");
            if (partial) {
                check(g.base.models.size() == 6 && g.loops.size() == 2,
                      "partial packet restores external MC/Loop IDs without requiring isolated closure");
                check(g.border.models == std::vector<int>({0, 1, 2, 3, 5, 4}),
                      "partial MC append preserves source owner-chain selection");
            }
            Budget redo;
            const auto again = restored.opposite->replay(restored.layer, redo);
            check(at(decode_vector_paint_archive(again.layer).faces, 0).color == 42,
                  "lazy Paint opposite retains after material content");
            data.layers[0] = restored.layer;
            const auto reopened = decode_cel(encode_cel(data));
            check(reopened.layers[0].family == 0x21200000, "merged typed result can save and reopen CEL");
        }
}
void source_markers_and_orphans() {
    auto source = decode_cel(pure_clear_research_v2::fixture()).layers[0];
    auto a = decode_vector_paint_archive(source);
    at(a.faces, 0).flags |= 0x10000000;
    auto gradient = decode_vector_gradation(at(a.gradations, 0));
    gradient.flags |= 0x10000000;
    at(a.gradations, 0) = encode_vector_gradation(gradient);
    auto texture = decode_vector_texture(at(a.textures, 0));
    texture.flags |= 0x10000000;
    at(a.textures, 0) = encode_vector_texture(texture);
    // An unowned opaque leaf is not consumed by a partial capture.
    a.gradations.push_back({9, Bytes{0, 0, 0, 0}, {}});
    a.face_high_water[4] = 9;
    source.specific = encode_vector_paint_archive(a);
    Budget budget;
    const auto partial = Edit::bind(source, VectorBounds{90, 90, 110, 110}, budget);
    const auto synced = partial->synchronize_source(source, budget);
    const auto g = decode_vector_paint_archive(synced);
    check(!(at(g.faces, 0).flags & 0x10000000) && !(decode_vector_gradation(at(g.gradations, 0)).flags & 0x10000000) &&
              !(decode_vector_texture(at(g.textures, 0)).flags & 0x10000000),
          "partial baseline synchronization returns consumed live source markers");
    check(at(g.gradations, 9) == Bytes({0, 0, 0, 0}),
          "unrelated unowned opaque material is not interpreted by partial capture");
    check(at(decode_vector_paint_archive(source).faces, 0).flags & 0x10000000,
          "source synchronization is atomic and owning");
    auto clean = decode_cel(pure_clear_research_v2::fixture()).layers[0];
    Budget full_budget;
    const auto full = Edit::bind(clean, std::nullopt, full_budget);
    check(full->synchronize_source(clean, full_budget).specific == clean.specific,
          "full binding does not consume temporary markers");
    auto live = clean;
    auto live_graph = decode_vector_paint_archive(live);
    VectorArchiveGradation orphan;
    orphan.flags = 1;
    orphan.start_x = 123;
    live_graph.gradations.push_back({9, encode_vector_gradation(orphan), {0xcc}});
    live_graph.face_high_water[4] = 9;
    live.specific = encode_vector_paint_archive(live_graph);
    Writer paint;
    paint.i32(1);
    paint.i32(1);
    paint.i32(2);
    paint.i32(0);
    paint.i32(9);
    paint.i32(0);
    paint.u8(0xbf);
    live.planes[2].specific = paint.data;
    Budget replay;
    auto unmarked = full->replay(live, replay);
    check(decode_vector_gradation(at(decode_vector_paint_archive(unmarked.layer).gradations, 9)).start_x == 123,
          "full clear preserves unmarked orphan material instead of resetting all pools");
    orphan.flags |= 0x10000000;
    at(live_graph.gradations, 9) = encode_vector_gradation(orphan);
    live.specific = encode_vector_paint_archive(live_graph);
    Budget marked_budget;
    auto marked = full->replay(live, marked_budget);
    check(decode_vector_paint_archive(marked.layer).gradations.size() == 1,
          "full Paint sweep releases premarked orphan material");
}
void allocator_order_and_null_images() {
    const auto empty = strokes({});
    for (bool reverse : {false, true}) {
        auto live = strokes({{0, 0, 0, 0}, {1, 1, 2, 100}, {2, 2, 4, 200}});
        if (reverse)
            live.planes[0].specific = refs({2, 1, 0});
        Budget budget;
        const auto item = Edit::bind(empty, std::nullopt, budget);
        const auto result = item->replay(live, budget);
        check(result.layer.runtime_vector_high_water[5] == (reverse ? -1 : 2),
              "LC release order produces native H literal rather than max active ID");
        check(decode_vector_paint_archive(result.layer).base.lines.empty(), "full clear removes linked LC content");
        Budget redo;
        const auto restored = result.opposite->replay(result.layer, redo);
        check(line_order(restored.layer) == (reverse ? std::vector<int>{2, 1, 0} : std::vector<int>{0, 1, 2}),
              "lazy full opposite retains source LC owner order");
    }
    auto source = strokes({{7, 5, 10, 100}}), live = source;
    auto a = decode_vector_paint_archive(source);
    auto m = at(a.base.models, 5);
    m.crosspoints = {7, 7};
    m.flags |= 0x30;
    at(a.base.models, 5) = m;
    VectorCrosspoint cp;
    for (unsigned i = 0; i < 14; ++i)
        cp.words[i] = 0x7fc00000u + i;
    a.base.crosspoints.push_back({7, cp, {0xab}});
    a.base.high_water[4] = 7;
    source.specific = encode_vector_paint_archive(a);
    live = source;
    Budget cp_budget;
    const auto cross_edit = Edit::bind(source, std::nullopt, cp_budget);
    const auto cross = cross_edit->replay(live, cp_budget);
    const auto c = decode_vector_paint_archive(cross.layer);
    check(at(c.base.crosspoints, 7).words == cp.words && cross.layer.runtime_vector_high_water[4] == 7,
          "same Cross in both MC pointers retains14 exact words with one live slot");
    auto texture = decode_vector_texture(pure_clear_research_v2::texture());
    texture.faces.clear();
    texture.metadata = ascii("live retained text");
    auto with_image = decode_vector_paint_archive(empty);
    with_image.textures.push_back({4, encode_vector_texture(texture), {0xb1}});
    with_image.face_high_water[5] = 4;
    live = empty;
    live.specific = encode_vector_paint_archive(with_image);
    auto without_image = with_image;
    texture.offscreen = Bytes(4, 0);
    texture.metadata = ascii("not copied");
    texture.origin_x = -77;
    at(without_image.textures, 4) = encode_vector_texture(texture);
    source = empty;
    source.specific = encode_vector_paint_archive(without_image);
    Budget tex_budget;
    const auto tex_edit = Edit::bind(source, std::nullopt, tex_budget);
    const auto result = tex_edit->replay(live, tex_budget);
    const auto target = decode_vector_texture(at(decode_vector_paint_archive(result.layer).textures, 4));
    check(target.offscreen != Bytes(4, 0) && target.metadata == ascii("live retained text") && target.origin_x == -77,
          "full null image leaves active destination image and RCString while copying scalar fields");
}
void singleton_shared_endpoint_and_child_identity() {
    auto source = strokes({{7, 5, 10, 0}, {90, 30, 20, 0}});
    auto a = decode_vector_paint_archive(source);
    std::erase_if(a.base.vertices, [](const auto& r) { return r.index >= 20; });
    a.border.vertices = {10, 11};
    at(a.base.vertices, 10) = {0, 0, {10, 20, 20}};
    at(a.base.vertices, 11) = {100, 0, {10}};
    at(a.base.subcurves, 20).vertex_a = 10;
    at(a.base.subcurves, 20).vertex_b = 10;
    at(a.base.models, 5).scalars = {0, 0, 101, 1, 0, 0, 101, 1};
    at(a.base.models, 30).scalars = {0, 0, 1, 1, 0, 0, 1, 1};
    at(a.base.lines, 7).archived_bounds = {0, 0, 101, 1};
    at(a.base.lines, 90).archived_bounds = {0, 0, 1, 1};
    source.specific = encode_vector_paint_archive(a);
    auto live = source;
    auto g = a;
    at(g.base.vertices, 10).x = 8;
    at(g.base.vertices, 10).y = 9;
    live.specific = encode_vector_paint_archive(g);
    Budget budget;
    const auto item = Edit::bind(source, VectorBounds{90, 0, 92, 1}, budget);
    auto out = item->replay(live, budget);
    auto result = decode_vector_paint_archive(out.layer);
    check(result.border.vertices == std::vector<int>({10, 11}),
          "modern logical ownership retains a surviving singleton Vertex once");
    check(at(result.base.vertices, 10).x == 8 && at(result.base.vertices, 10).y == 9 &&
              at(result.base.vertices, 10).subcurves == std::vector<int>({10, 20, 20}),
          "shared active endpoint retains live xy and complete duplicate adjacency");
    auto paint = decode_cel(pure_clear_research_v2::fixture()).layers[0];
    Budget bind;
    const auto history = Edit::bind(paint, VectorBounds{90, 90, 110, 110}, bind);
    auto reordered = paint;
    std::swap(reordered.planes[0], reordered.planes[3]);
    reordered.planes[0].common.opacity = 21;
    Budget replay;
    const auto changed = history->replay(reordered, replay);
    check(changed.layer.planes[0].common.opacity == 21 && changed.layer.planes[3].family == 0x21110001,
          "child reordering resolves unique bound identities and preserves current properties");
    auto other = paint;
    other.common.runtime_identity += 100;
    Budget missing;
    rejects([&] { history->replay(other, missing); },
            "different owner identity rejects independently of matching child slots");
}
void zero_cached_box() {
    auto source = strokes({}), live = source;
    auto a = decode_vector_paint_archive(source);
    VectorModelCurve model;
    model.flags = 0x10001;
    model.line = 0;
    model.targets = {-1, -1};
    model.crosspoints = {-1, -1};
    a.base.models.push_back({0, model, {}});
    a.base.lines.push_back({0, {{{0, 0}}, 0, 123, {}}, {}});
    a.border.models = {0};
    a.base.high_water[3] = a.base.high_water[5] = 0;
    source.specific = encode_vector_paint_archive(a);
    source.planes[0].specific = refs({0});
    at(a.base.lines, 0).color = 456;
    live.specific = encode_vector_paint_archive(a);
    live.planes[0].specific = refs({0});
    Budget budget;
    const auto item = Edit::bind(source, VectorBounds{}, budget);
    const auto out = item->replay(live, budget);
    const auto result = decode_vector_paint_archive(out.layer);
    check(at(result.base.lines, 0).color == 123 && at(result.base.models, 0).flags == 1,
          "native four-comparison gate admits zero cached MC and LC boxes inside expanded zero window");
}
Layer disjoint_models(int count, int shift, int x) {
    auto l = strokes({});
    l.planes.clear();
    auto a = decode_vector_paint_archive(l);
    for (int i = 0; i < count; ++i) {
        const int sc = shift + i, v = 2 * sc;
        a.base.vertices.push_back({v, {x, 0, {sc}}, {}});
        a.base.vertices.push_back({v + 1, {x + 16, 16, {sc}}, {}});
        a.base.subcurves.push_back({sc, {v, v + 1, x + 8, 8, sc, {}}, {}});
        VectorModelCurve m;
        m.subcurves = {sc};
        m.flags = 1;
        m.line = -1;
        m.targets = {-1, -1};
        m.crosspoints = {-1, -1};
        m.scalars = {x, 0, x + 16, 16, x, 0, x + 16, 16};
        a.base.models.push_back({sc, m, {}});
        a.border.vertices.insert(a.border.vertices.end(), {v, v + 1});
        a.border.models.push_back(sc);
    }
    a.base.high_water = {2 * (shift + count) - 1, -1, shift + count - 1, shift + count - 1, -1, -1};
    l.specific = encode_vector_paint_archive(a);
    return l;
}
void effective_window_and_merged_limits() {
    auto source = strokes({{40, 20, 40, 0}, {7, 5, 10, 100}, {90, 30, 60, 200}}), live = source;
    auto a = decode_vector_paint_archive(source);
    a.base.vertices.push_back({999, {12, 34, {}}, {}});
    a.base.high_water[0] = 999;
    source.specific = encode_vector_paint_archive(a);
    a = decode_vector_paint_archive(live);
    at(a.base.lines, 40).color = 123;
    live.specific = encode_vector_paint_archive(a);
    Budget budget;
    const auto item = Edit::bind(source, VectorBounds{100, 0, 0, 1}, budget);
    const auto result = item->replay(live, budget);
    const auto g = decode_vector_paint_archive(result.layer);
    check(item->window() == VectorBounds{84, -16, 16, 17} && at(g.base.lines, 40).color == 0xfedcba9876543210,
          "invalid stored rectangle uses null effective ROI for partial owner walks");
    check(g.base.vertices.size() == 6, "invalid ROI retains partial item semantics and omits unowned source records");
    source = disjoint_models(513, 0, 100);
    live = disjoint_models(513, 10000, 300);
    const auto original = live.specific;
    Budget merged;
    const auto large = Edit::bind(source, VectorBounds{100, 0, 116, 16}, merged);
    const auto combined = large->replay(live, merged);
    const auto graph = decode_vector_paint_archive(combined.layer);
    check(graph.base.models.size() == 1026 && graph.base.vertices.size() == 2052 &&
              at(graph.base.models, 0).subcurves.front() == 0 &&
              at(graph.base.models, 10512).subcurves.front() == 10512,
          "partial replay merges disjoint models without dropping either range");
    check(live.specific == original, "preparing a merged replay leaves the live receiver intact");
}
void nullable_copy_sentinels() {
    auto source = strokes({}), live = source;
    auto a = decode_vector_paint_archive(source);
    a.base.vertices.push_back({0, {10, 20, {-9, -1}}, {}});
    a.base.subcurves.push_back({0, {-3, -4, 0, 0, -5, {}}, {}});
    VectorModelCurve model;
    model.line = -7;
    model.crosspoints = {-8, -9};
    model.targets = {-1, -1};
    a.base.models.push_back({0, model, {}});
    a.base.high_water = {0, -1, 0, 0, -1, -1};
    a.faces.push_back({0, {-3, 2, 0, -7}, {}});
    a.face_high_water[2] = 0;
    VectorArchiveGradation gradient;
    gradient.flags = 1;
    gradient.faces = {-9, -1};
    a.gradations.push_back({0, encode_vector_gradation(gradient), {}});
    a.face_high_water[4] = 0;
    VectorArchiveTexture texture;
    texture.offscreen = Bytes(4, 0);
    texture.flags = 1;
    texture.faces = {-8};
    a.textures.push_back({0, encode_vector_texture(texture), {}});
    a.face_high_water[5] = 0;
    source.specific = encode_vector_paint_archive(a);
    Budget budget;
    const auto item = Edit::bind(source, std::nullopt, budget);
    const auto result = item->replay(live, budget);
    const auto g = decode_vector_paint_archive(result.layer);
    check(at(g.base.vertices, 0).subcurves == std::vector<int>({-1, -1}),
          "copied nullable Vertex adjacency maps all negative sentinels to NULL ID");
    check(at(g.base.subcurves, 0).vertex_a == -1 && at(g.base.subcurves, 0).vertex_b == -1 &&
              at(g.base.subcurves, 0).model == -1,
          "full SC copy canonicalizes nullable endpoints and parent");
    check(at(g.base.models, 0).line == -1 && at(g.base.models, 0).crosspoints == std::array<int, 2>{-1, -1},
          "copied MC line and Cross null pointers serialize as minus1");
    check(at(g.faces, 0).region == -1 && at(g.faces, 0).material == -1,
          "copied Face null Region and material canonicalize");
    check(decode_vector_gradation(at(g.gradations, 0)).faces == std::vector<int>({-1, -1}) &&
              decode_vector_texture(at(g.textures, 0)).faces == std::vector<int>({-1}),
          "material backlists preserve NULL occurrence count with canonical IDs");
}
void texture_physical_blocks() {
    for (int depth : {1, 2, 8, 16, 24, 32, 64}) {
        Writer header, extent, blocks, body, framed;
        header.u16(0x100);
        header.u32(513);
        header.u32(1);
        header.u32(depth);
        header.f64(72);
        header.u32(3);
        header.u8(depth == 24 ? 4 : depth == 32 || depth == 64 ? 3 : 0);
        for (int n : {0, 0, 513, 1})
            extent.i32(n);
        extent.u8(0);
        Bytes zero(256 * 256 * depth / 8, 0), edge = zero;
        edge.back() = 0x5a;
        blocks.u8(1);
        blocks.u32(std::uint32_t(zero.size()));
        blocks.raw(zero);
        blocks.u8(0);
        blocks.u8(1);
        blocks.u32(std::uint32_t(edge.size()));
        blocks.raw(edge);
        body.section(header.data);
        body.section(extent.data);
        body.section(blocks.data);
        framed.section(body.data);
        auto source = strokes({}), live = source;
        auto a = decode_vector_paint_archive(source);
        VectorArchiveTexture texture;
        texture.offscreen = framed.data;
        texture.flags = 1;
        a.textures.push_back({4, encode_vector_texture(texture), {}});
        a.face_high_water[5] = 4;
        source.specific = encode_vector_paint_archive(a);
        Budget budget;
        const auto item = Edit::bind(source, std::nullopt, budget);
        const auto result = item->replay(live, budget);
        const auto raw = decode_vector_texture(at(decode_vector_paint_archive(result.layer).textures, 4)).offscreen;
        Reader reader(raw);
        const auto image = decode_offscreen(reader);
        check(image.depth == depth && image.tiles.size() == 2 && !image.tiles.contains({1, 0}),
              "Texture CopyAll preserves sparse physical holes at every canonical depth");
        check(*image.tiles.at({0, 0}) == zero,
              "Texture CopyAll keeps allocated all-zero blocks instead of optimizing them away");
        check(*image.tiles.at({2, 0}) == edge,
              "Texture CopyAll keeps complete edge block padding at every canonical depth");
    }
}
void persistent_manager() {
    const auto raw = VectorBounds{100, 0, 116, 16};
    auto before = strokes({{40, 20, 40, 0}, {7, 5, 10, 100}, {90, 30, 60, 200}});
    auto post = strokes({{40, 20, 40, 0}, {11, 8, 14, 100}, {90, 30, 60, 200}});
    Budget budget;
    auto manager = Manager::ensure({}, before, budget);
    check(at(manager->paint_baseline()->base.models, 5).flags == 1,
          "fresh manager baseline performs full low16 copy before partial binding");
    check(Manager::ensure(manager, post, budget) == manager,
          "same owner reuses baseline even when live content differs");
    const auto bound = manager->bind(post, raw, budget);
    check(line_order(*bound.manager->baseline_owner()) == std::vector<int>({40, 90, 11}),
          "binder synchronizes baseline by clear and partial append without copying live complete LC order");
    auto undo = bound.manager->replay(*bound.edit, post, budget);
    check(line_order(undo.layer) == std::vector<int>({40, 7, 90}) &&
              line_order(*undo.manager->baseline_owner()) == std::vector<int>({40, 7, 90}),
          "paired partial replay restores complete LC order on both receivers");
    auto redo = undo.manager->replay(*undo.opposite, undo.layer, budget);
    check(line_order(redo.layer) == std::vector<int>({40, 11, 90}) &&
              line_order(*redo.manager->baseline_owner()) == std::vector<int>({40, 11, 90}),
          "paired redo mirrors lazy opposite and complete order");
    auto full = manager->bind(post, std::nullopt, budget);
    auto full_undo = full.manager->replay(*full.edit, post, budget);
    check(line_order(*full_undo.manager->baseline_owner()) == std::vector<int>({40, 7, 90}),
          "full null ROI still mirrors the current baseline");
    auto forced = Manager::ensure(manager, post, budget, true);
    check(forced != manager && line_order(*forced->baseline_owner()) == line_order(post),
          "explicit force recreates baseline from current source");
    auto other = before;
    other.common.runtime_identity = 200;
    auto switched = Manager::ensure(manager, other, budget);
    const auto switched_content = switched->paint_baseline();
    auto unpaired = switched->replay(*bound.edit, post, budget);
    check(unpaired.manager->paint_baseline() == switched_content &&
              unpaired.manager->baseline_owner()->common.runtime_identity == 200,
          "replay of another source does not rebind or mirror the current baseline");
    Layer raster;
    raster.family = 0x20000000;
    raster.common.runtime_identity = 300;
    auto nonpaint = Manager::ensure(manager, raster, budget);
    check(!nonpaint->paint_baseline() && !nonpaint->replay(*bound.edit, post, budget).manager->paint_baseline(),
          "switching to another source family discards Paint baseline without replay rebinding it");
    auto different = before;
    different.planes[0].family = 0x21120001;
    auto item = Edit::bind(different, std::nullopt, budget);
    auto incompatible = manager->replay(*item, different, budget);
    check(incompatible.manager->paint_baseline() == manager->paint_baseline(),
          "same owner with incompatible child families skips baseline mirror");
    Budget exhausted;
    exhausted.bytes = retas::capacity::bytes;
    rejects([&] { bound.manager->replay(*bound.edit, post, exhausted); },
            "paired replay shares a bounded ledger before publication");
    check(line_order(*bound.manager->baseline_owner()) == std::vector<int>({40, 90, 11}),
          "failed replay preserves the immutable manager");
    Budget live_cost, mirror_cost;
    (void)bound.edit->replay(post, live_cost);
    (void)bound.manager->replay(*bound.edit, post, mirror_cost);
    check(mirror_cost.bytes > live_cost.bytes, "paired baseline copy consumes the same ledger after live replay");
    Budget late;
    late.bytes = retas::capacity::bytes - live_cost.bytes - (mirror_cost.bytes - live_cost.bytes) / 2;
    const auto start = late.bytes;
    const auto original = encode_vector_paint_archive(*bound.manager->paint_baseline());
    const auto high = bound.manager->baseline_owner()->runtime_vector_high_water;
    rejects([&] { bound.manager->replay(*bound.edit, post, late); },
            "late baseline mirror exhaustion rejects after preparing the live layer");
    check(late.bytes >= start + live_cost.bytes &&
              encode_vector_paint_archive(*bound.manager->paint_baseline()) == original &&
              bound.manager->baseline_owner()->runtime_vector_high_water == high,
          "late mirror failure retains baseline content, complete order and allocator H");
    std::stop_source stop;
    stop.request_stop();
    Budget cancelled{0, 0, stop.get_token()};
    rejects([&] { Manager::ensure(manager, before, cancelled); },
            "cancelled manager preparation rejects even when reusing its owner");
}
void baseline_markers_materials_and_retired_backing() {
    auto before = strokes({});
    Plane p;
    p.family = 0x22100001;
    p.common.runtime_identity = 102;
    Writer lists;
    lists.i32(1);
    lists.i32(0);
    lists.i32(1);
    lists.i32(0);
    lists.i32(0);
    p.specific = lists.data;
    before.planes.push_back(p);
    auto a = decode_vector_paint_archive(before);
    a.faces.push_back({0, {-1, 0x10000001u, 11, -1}, {}});
    a.face_high_water[2] = 0;
    VectorArchiveGradation grad;
    grad.flags = 1;
    grad.start_x = 10;
    a.gradations.push_back({0, encode_vector_gradation(grad), {}});
    a.face_high_water[4] = 0;
    before.specific = encode_vector_paint_archive(a);
    auto post = before;
    at(a.faces, 0).flags = 1;
    at(a.faces, 0).color = 77;
    grad.flags = 0x10000001;
    grad.start_x = 999;
    at(a.gradations, 0) = encode_vector_gradation(grad);
    post.specific = encode_vector_paint_archive(a);
    Budget budget;
    auto manager = Manager::ensure({}, before, budget);
    auto bound = manager->bind(post, VectorBounds{100, 0, 116, 16}, budget);
    const auto baseline = *bound.manager->paint_baseline();
    check(decode_vector_gradation(at(baseline.gradations, 0)).start_x == 10,
          "existing partial baseline material keeps its style while copying source backlist");
    check(!(decode_vector_gradation(at(decode_vector_paint_archive(bound.source).gradations, 0)).flags & 0x10000000u),
          "binder consumes live source temporary markers before the indication tail");
    auto undone = bound.manager->replay(*bound.edit, bound.source, budget);
    check(at(decode_vector_paint_archive(undone.layer).faces, 0).color == 77,
          "fresh full baseline normalizes an outside-ROI Face marker before partial primary membership");
    auto linked = strokes({{7, 5, 10, 100}});
    auto g = decode_vector_paint_archive(linked);
    VectorArchiveLoop loop;
    loop.region = -1;
    loop.members = {{5, 0}};
    g.loops.push_back({99, loop, {}});
    g.face_high_water[0] = 99;
    at(g.base.models, 5).targets[0] = 99;
    at(g.base.models, 5).target_kinds[0] = 0;
    linked.specific = encode_vector_paint_archive(g);
    auto persistent = Manager::ensure({}, linked, budget);
    auto empty = strokes({});
    auto first = persistent->bind(empty, VectorBounds{100, 0, 116, 16}, budget);
    check(first.manager->paint_baseline()->base.models.empty(),
          "first bind retires linked MC while retaining inactive backing");
    const auto h = first.manager->baseline_owner()->runtime_vector_high_water;
    auto draw_cache = Manager::ensure(first.manager, empty, budget, false, true);
    check(draw_cache->draw_baseline(),
          "Paint cache with active Loop to retired MC switches to Draw without archive serialization");
    auto plain_cache = Manager::ensure(draw_cache, empty, budget);
    check(plain_cache->baseline_owner()->runtime_vector_high_water == h,
          "mode bridge alone preserves exact optional high-water metadata");
    auto draw_transfer = draw_cache->bind_draw(empty, empty, {}, {}, budget);
    auto paint_cache = Manager::ensure(draw_transfer.manager, empty, budget);
    check(paint_cache->paint_baseline()->base.models.empty() &&
              paint_cache->paint_baseline()->loops.size() == first.manager->paint_baseline()->loops.size() &&
              paint_cache->baseline_owner()->runtime_vector_high_water[3] == h[3],
          "Draw transfer retains inactive backing and model allocator high-water state");
    auto second = paint_cache->bind(strokes({{7, 5, 10, 100}}), VectorBounds{100, 0, 116, 16}, budget);
    check(at(second.manager->paint_baseline()->base.models, 5).targets[0] == 99,
          "later fixed-ID MC reuse retains the retired slot null-side residual across items");
    linked = strokes({{7, 5, 10, 100}});
    g = decode_vector_paint_archive(linked);
    VectorArchiveRegion region;
    region.outer.region = 0;
    region.outer.members = {{5, 0}};
    region.outer.archived_bounds = {200, -100, 400, 100};
    g.regions.push_back({0, region, {}});
    g.border.regions = {0};
    g.face_high_water[1] = 0;
    at(g.base.models, 5).targets[0] = 0;
    at(g.base.models, 5).target_kinds[0] = 1;
    linked.specific = encode_vector_paint_archive(g);
    persistent = Manager::ensure({}, linked, budget);
    first = persistent->bind(empty, VectorBounds{100, 0, 116, 16}, budget);
    check(first.manager->paint_baseline()->base.models.empty() &&
              first.manager->paint_baseline()->border.regions == std::vector<int>({0}),
          "cached Region box can preserve an active owner referring to retired MC backing");
    draw_cache = Manager::ensure(first.manager, empty, budget, false, true);
    draw_transfer = draw_cache->bind_draw(empty, empty, {}, {}, budget);
    paint_cache = Manager::ensure(draw_transfer.manager, empty, budget);
    second = paint_cache->bind(empty, VectorBounds{300, 0, 301, 1}, budget);
    check(second.manager->paint_baseline()->border.regions.empty(),
          "partial capture and clear query the retained MC through active Region pointers");
    check(first.manager->paint_baseline()->border.regions == std::vector<int>({0}),
          "backing-aware queries leave the previous immutable baseline intact");
}
}  // namespace
int main() {
    try {
        windows_and_order();
        full_and_residuals();
        admission_and_atomicity();
        paint_materials_and_external_ids();
        source_markers_and_orphans();
        allocator_order_and_null_images();
        singleton_shared_endpoint_and_child_identity();
        zero_cached_box();
        effective_window_and_merged_limits();
        nullable_copy_sentinels();
        texture_physical_blocks();
        persistent_manager();
        baseline_markers_materials_and_retired_backing();
        std::cout << checks << " Paint history assertions passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "Paint history: " << e.what() << '\n';
        return 1;
    }
}
