#include "retas/joint_line.hpp"
#include "retas/vector_face_archive.hpp"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <limits>
using namespace retas;
namespace {
unsigned owner_family = 0x21200000;
int checks{};
std::size_t forbidden{}, watched{}, copies{}, stop_on_copy{}, fail_on_copy{};
bool observed{};
std::stop_source* allocation_stop{};
void check(bool b, const char* why) {
    ++checks;
    if (!b)
        throw std::runtime_error(why);
}
template <class T> T& get(std::vector<VectorPoolRecord<T>>& pool, int id) {
    const auto i = std::ranges::find(pool, id, &VectorPoolRecord<T>::index);
    if (i == pool.end())
        throw std::runtime_error("dead test identity");
    return i->value;
}
VectorPaintArchive rods(std::vector<std::pair<VectorFaceVertex, VectorFaceVertex>> points) {
    VectorPaintArchive a;
    a.base.high_water.fill(-1);
    a.face_high_water.fill(-1);
    a.border.common.resolution = 2304;
    VectorArchiveRegion exterior;
    exterior.outer.region = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const int id = int(i), v = id * 2;
        const auto [p, q] = points[i];
        for (auto [index, xy] : {std::pair{v, p}, std::pair{v + 1, q}}) {
            a.base.vertices.push_back({index, {xy.x, xy.y, {id}}, {}});
            a.border.vertices.push_back(index);
        }
        const int x = (p.x + q.x) / 2, y = (p.y + q.y) / 2;
        a.base.subcurves.push_back({id, {v, v + 1, x, y, id, {}}, {}});
        VectorModelCurve m;
        m.flags = 3;
        m.line = -1;
        m.targets = {id, id};
        m.target_kinds = {0, 0};
        m.crosspoints = {-1, -1};
        m.subcurves = {id};
        const VectorBounds box{std::min(p.x, q.x), std::min(p.y, q.y), std::max(p.x, q.x) + 1, std::max(p.y, q.y) + 1};
        m.scalars = {box.left, box.top, box.right, box.bottom, 0, 0, 0, 0};
        a.base.models.push_back({id, m, {}});
        a.border.models.push_back(id);
        a.loops.push_back({id, {{{id, 1}, {id, 0}}, 0, box, {}}, {}});
        exterior.holes.push_back(id);
    }
    a.regions.push_back({0, exterior, {}});
    a.border.regions = {0};
    a.base.high_water = {int(points.size() * 2) - 1, -1, int(points.size()) - 1, int(points.size()) - 1, -1, -1};
    a.face_high_water = {int(points.size()) - 1, 0, -1, -1, -1, -1};
    return a;
}
Layer layer(const VectorPaintArchive& a, unsigned bits = 32) {
    Layer l;
    l.family = owner_family;
    l.common.resolution = 144;
    l.common.depth = int(bits);
    Plane p;
    p.family = bits == 32 ? 0x22100001 : 0x22100002;
    p.common.resolution = 2304;
    p.common.depth = 0;
    Writer w;
    w.i32(0);
    w.i32(0);
    w.i32(0);
    p.specific = w.data;
    l.planes = {p};
    l.specific = encode_vector_paint_archive(a);
    return l;
}
VectorPaintArchive input_literal() {
    auto a = rods({{{0, 0}, {-32, 0}}, {{0, 0}, {0, 32}}, {{-32, 16}, {-30, 18}}});
    a.border.common.depth = 0;
    get(a.base.subcurves, 1).vertex_a = 0;
    get(a.base.vertices, 0).subcurves = {0, 1};
    std::erase_if(a.base.vertices, [](const auto& v) { return v.index == 2; });
    std::erase(a.border.vertices, 2);
    get(a.base.subcurves, 2).control_x = 32;
    get(a.base.subcurves, 2).control_y = -16;
    auto& target = get(a.base.models, 2);
    target.flags = 2;
    target.line = 0;
    target.scalars = {-32, -16, 33, 19, -48, -32, 49, 35};
    get(a.loops, 2).archived_bounds = {-32, -16, 33, 19};
    VectorLine line;
    line.members = {{2, 1}};
    line.half_width_bits = 0x41800000;
    line.color = 0x0000123456789abcull;
    line.archived_bounds = {-48, -32, 49, 35};
    a.base.lines = {{0, line, {}}};
    a.base.high_water[5] = 0;
    return a;
}
VectorPaintArchive output_literal() {
    auto a = input_literal();
    get(a.base.vertices, 4).subcurves = {3};
    get(a.base.vertices, 5).subcurves = {4};
    a.base.vertices.insert(a.base.vertices.begin() + 2, {2, {0, 0, {3, 4}}, {}});
    a.border.vertices.push_back(2);
    a.base.subcurves.pop_back();
    a.base.subcurves.push_back({3, {4, 2, 0, 0, 3, {}}, {}});
    a.base.subcurves.push_back({4, {2, 5, 1, 1, 4, {}}, {}});
    auto old = a.base.models.back().value;
    a.base.models.pop_back();
    old.subcurves = {3};
    old.scalars = {-32, 0, 1, 17, -48, -16, 17, 33};
    a.base.models.push_back({3, old, {}});
    old.subcurves = {4};
    old.scalars = {-30, 0, 2, 19, -46, -16, 18, 35};
    a.base.models.push_back({4, old, {}});
    a.border.models = {0, 1, 3, 4};
    get(a.loops, 2).members = {{3, 1}, {4, 1}, {4, 0}, {3, 0}};
    get(a.base.lines, 0).members = {{3, 1}, {4, 1}};
    a.base.high_water = {5, -1, 4, 4, -1, 0};
    return a;
}
Layer owner_literal(const VectorPaintArchive& a, int bits) {
    auto l = layer(a, unsigned(bits));
    l.common.width = l.common.height = 8;
    l.common.flags[2] = 1;
    Plane p;
    p.family = bits == 32 ? 0x21110001 : 0x21120001;
    p.common.resolution = 2304;
    p.common.depth = 0;
    p.common.flags[2] = 1;
    Writer w;
    w.i32(1);
    w.i32(0);
    p.specific = w.data;
    l.planes.insert(l.planes.begin(), p);
    return l;
}

DocumentData document_literal(int bits, bool output = false) {
    auto d = make_document(8, 8, bits);
    d.layers[0] = owner_literal(output ? output_literal() : input_literal(), bits);
    return d;
}
void blank(const DocumentData& d, int bits) {
    const auto image = d.composite(bits);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            check(image.pixel(x, y) == Pixel{}, "every canvas pixel is the independent transparent RGBA literal");
            check(d.composite_pixel(x, y) == image.pixel(x, y), "single sample and whole stored consumer agree");
        }
}
JointLineSettings settings() {
    JointLineSettings s;
    s.gap_px = 1;
    return s;
}
void cut_literal() {
    for (int bits : {32, 64}) {
        const auto input = document_literal(bits), expected = document_literal(bits, true);
        check(can_apply_joint_line(input, settings()),
              "native query admits both Face-layer owners with an active pure-Line child");
        auto direct = input;
        const auto r = apply_joint_line(direct, settings(), false, Rect{0, 0, 1, 1});
        check(r.handled && !r.performed && r.storage_changed && !r.history_recorded && !r.cancelled,
              "public direct cut-only separates topology storage from native BOOL");
        check(encode_cel(direct) == encode_cel(expected),
              "public direct entire CEL matches independently authored target split literal");
        blank(direct, bits);
        check(encode_cel(decode_cel(encode_cel(direct))) == encode_cel(expected),
              "actual full CEL save/reopen retains physical LC/Loop lists and caches");
        Document doc(input);
        auto result = execute_joint_line(doc, settings(), false, Rect{0, 0, 1, 1});
        check(result.handled && !result.performed && result.storage_changed && result.history_recorded &&
                  doc.can_undo(),
              "public execute publishes cut-only VecPaint history using converter damage");
        check(result.dirty == Rect{-2, -1, 5, 3},
              "cut-only target context damage preserves native raw floor and max+1");
        check(encode_cel(doc.data) == encode_cel(expected), "execute full CEL equals independent literal");
        doc.set_region_selection(rectangle_selection({4, 4, 1, 1}));
        const auto later_selection = doc.region_selection;
        doc.undo();
        check(encode_cel(doc.data) == encode_cel(input) && doc.region_selection == later_selection && !doc.can_undo() &&
                  doc.can_redo(),
              "one Undo restores source CEL and preserves later selection");
        doc.redo();
        check(encode_cel(doc.data) == encode_cel(expected) && doc.region_selection == later_selection &&
                  !doc.can_redo(),
              "one Redo restores literal CEL and preserves later selection");
        blank(doc.data, bits);
    }
}
void stale_outer_box() {
    for (int bits : {32, 64}) {
        auto input = document_literal(bits);
        auto a = input_literal();
        get(a.regions, 0).outer.archived_bounds = {100, 100, 200, 200};
        input.layers[0] = owner_literal(a, bits);
        auto expected = document_literal(bits, true);
        auto out = output_literal();
        get(out.regions, 0).outer.archived_bounds = {100, 100, 200, 200};
        expected.layers[0] = owner_literal(out, bits);
        const auto r = apply_joint_line(input, settings(), false, Rect{0, 0, 1, 1});
        check(r.handled && r.storage_changed && !r.performed && encode_cel(input) == encode_cel(expected),
              "empty outer uses all hole bounds for actual public Region gate, preserving stale saved outer bytes");
    }
}
void selected_sessions() {
    for (int bits : {32, 64})
        for (int state : {1, 2, 3, 4}) {
            Document doc(document_literal(bits));
            RegionSelection sel;
            sel.state = SelectionLayerState(state);
            sel.bounds = {0, 0, 1, 1};
            sel.carrier_size = {8, 8};
            if (state >= 3) {
                auto m = std::make_shared<BinaryMask>(8, 8);
                m->set(0, 0);
                m->materialize_block(0, 0);
                sel.mask = m;
            }
            doc.set_region_selection(sel);
            const auto before = doc.region_selection;
            JointLineSession session(doc, settings(), false);
            const auto r = session.finish();
            check(r.handled && !r.performed && r.storage_changed && r.history_recorded,
                  "captured actual selection states1/2/3/4 all publish native samepoint cut");
            check(encode_cel(doc.data) == encode_cel(document_literal(bits, true)) && doc.region_selection == before,
                  "selected public Session full CEL literal and original selection retained");
            check(!session.finish().handled, "terminal command session cannot append another history item");
            doc.undo();
            check(encode_cel(doc.data) == encode_cel(document_literal(bits)),
                  "selected Session Undo restores source literal");
            doc.redo();
            blank(doc.data, bits);
        }
}
void mask_extent_fallback() {
    for (int bits : {32, 64})
        for (int state : {3, 4}) {
            Document d(document_literal(bits));
            auto m = std::make_shared<BinaryMask>(8, 8);
            m->set(0, 0);
            RegionSelection sel;
            sel.state = SelectionLayerState(state);
            sel.bounds = {1, 0, 1, 1};
            sel.carrier_size = {8, 8};
            sel.mask = m;
            d.set_region_selection(sel);
            const auto r = execute_joint_line_menu(d, settings(), false);
            check(r.handled && !r.performed && r.storage_changed && r.history_recorded &&
                      encode_cel(d.data) == encode_cel(document_literal(bits, true)),
                  "Paint disjoint mask clip retains actual extent while Region prefilter consumes distinct stored ROI");
        }
}
void translated_scope() {
    for (int bits : {32, 64}) {
        Document d(document_literal(bits));
        d.set_region_selection(rectangle_selection({1, 0, 1, 1}, {-1, 0}, {8, 8}));
        const auto r = execute_joint_line_menu(d, settings(), false);
        check(r.handled && !r.performed && r.history_recorded &&
                  encode_cel(d.data) == encode_cel(document_literal(bits, true)),
              "Paint/Select rectangle translates reference origin to owner before raw scope binding");
        d = Document(document_literal(bits));
        d.data.layers[0].common.x = 3;
        d.data.layers[0].common.y = 4;
        d.set_region_selection(rectangle_selection({1, 0, 1, 1}, {2, 4}, {8, 8}));
        auto expected = document_literal(bits, true);
        expected.layers[0].common.x = 3;
        expected.layers[0].common.y = 4;
        const auto shifted = execute_joint_line_menu(d, settings(), false);
        check(shifted.handled && !shifted.performed && shifted.storage_changed && shifted.history_recorded &&
                  shifted.dirty == Rect{1, 3, 5, 3} && encode_cel(d.data) == encode_cel(expected),
              "nonzero Paint/Select owner origin translates point scope and document damage exactly once");
    }
}

void ordinary_special() {
    for (int bits : {32, 64}) {
        auto a = rods({{{0, 0}, {-32, 0}}, {{32, -32}, {32, 32}}});
        auto d = make_document(8, 8, bits);
        d.layers[0] = layer(a, bits);
        d.layers[0].common.width = d.layers[0].common.height = 8;
        d.layers[0].planes[0].common.flags[2] = 1;
        auto s = settings();
        s.gap_px = 3;
        Document doc(d);
        const auto r = execute_joint_line(doc, s, false, Rect{0, 0, 3, 1});
        check(r.handled && r.performed && r.storage_changed && r.history_recorded,
              "ordinary actual public Region command completes one connector and history");
        auto out = decode_vector_paint_archive(doc.data.layers[0]);
        check(std::ranges::count_if(out.base.models, [](const auto& m) { return m.value.flags == 0x41; }) == 1,
              "JINT ordinary connector persists exact MC0x41 instead of BFIL1");
        check(out.base.models.size() == 4 && out.loops.size() == 1 && out.border.regions == std::vector<int>{0},
              "ordinary public command commits full native connected rod topology");
        blank(doc.data, bits);
        const auto after = encode_cel(doc.data);
        doc.undo();
        check(encode_cel(doc.data) == encode_cel(d), "ordinary public Undo restores complete input");
        doc.redo();
        check(encode_cel(doc.data) == after, "ordinary public Redo restores every saved pool field");
        a = rods({{{0, 0}, {-32, 0}}, {{8, 0}, {8, 32}}});
        get(a.base.models, 0).flags = 0x33;
        get(a.base.models, 0).line = 0;
        VectorLine lc;
        lc.members = {{0, 1}};
        lc.half_width_bits = 0x40000000;
        lc.color = 0x0000123456789abcull;
        lc.archived_bounds = {-35, -3, 4, 4};
        a.base.lines = {{0, lc, {0xd2}}};
        a.base.high_water[5] = 0;
        d = make_document(8, 8, bits);
        d.layers[0] = owner_literal(a, bits);
        const auto input = encode_cel(d);
        doc = Document(d);
        const auto special = execute_joint_line(doc, settings(), false, Rect{0, 0, 1, 1});
        check(special.handled && special.performed && special.history_recorded,
              "actual public special source replacement completes and publishes");
        out = decode_vector_paint_archive(doc.data.layers[0]);
        const auto& result_line = get(out.base.lines, 0);
        check(result_line.color == lc.color && result_line.half_width_bits == lc.half_width_bits &&
                  out.base.lines[0].suffix == Bytes{0xd2} && result_line.members.size() == 1,
              "special actual public command preserves full original LC material and opaque envelope");
        check(get(out.base.models, result_line.members[0].model).flags == 0x33 &&
                  std::ranges::none_of(out.base.models, [](const auto& m) { return m.value.flags == 0x41; }),
              "special replacement ignores JINT extra and clones complete source flags");
        blank(doc.data, bits);
        const auto final = encode_cel(doc.data);
        check(encode_cel(decode_cel(final)) == final,
              "special complete CEL save/reopen preserves all backlinks and side lists");
        doc.undo();
        check(encode_cel(doc.data) == input, "special public Undo restores full original LC and graph");
        doc.redo();
        check(encode_cel(doc.data) == final, "special public Redo restores exact replacement graph");
    }
}

DocumentData colored_source(int bits) {
    auto a = rods({{{0, 16}, {0, 64}}, {{0, 64}, {64, 64}}, {{64, 64}, {64, 0}}, {{64, 0}, {0, 0}}});
    a.border.common.depth = 0;
    for (int i = 1; i < 4; ++i) {
        get(a.base.subcurves, i).vertex_a = 2 * i - 1;
        get(a.base.subcurves, i).model = 0;
        get(a.base.vertices, 2 * i - 1).subcurves = {i - 1, i};
    }
    std::erase_if(a.base.vertices, [](const auto& v) { return v.index == 2 || v.index == 4 || v.index == 6; });
    std::erase_if(a.border.vertices, [](int id) { return id == 2 || id == 4 || id == 6; });
    get(a.base.models, 0).subcurves = {0, 1, 2, 3};
    get(a.base.models, 0).scalars = {0, 0, 65, 65, 0, 0, 0, 0};
    std::erase_if(a.base.models, [](const auto& m) { return m.index != 0; });
    a.border.models = {0};
    std::erase_if(a.loops, [](const auto& l) { return l.index != 0; });
    get(a.loops, 0).archived_bounds = {0, 0, 65, 65};
    get(a.regions, 0).holes = {0};
    get(a.regions, 0).faces = {0};
    a.faces = {{0, {0, 1, 0xffff00000000ffffull, -1}, {}}};
    a.face_high_water[2] = 0;
    auto d = make_document(8, 8, bits);
    d.layers[0] = layer(a, bits);
    d.layers[0].common.width = d.layers[0].common.height = 8;
    d.layers[0].planes[0].common.flags[2] = 1;
    Writer refs;
    refs.i32(1);
    refs.i32(0);
    refs.i32(0);
    refs.i32(0);
    d.layers[0].planes[0].specific = refs.data;
    return d;
}
void colored_pixels(const DocumentData& d, int bits) {
    const auto image = d.composite(bits);
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 8; ++x) {
            const auto wanted = x < 4 && y < 4 ? Pixel::rgba8(255, 0, 0) : Pixel{};
            check(image.pixel(x, y) == wanted,
                  "axis-aligned ordinary closure complete RGBA matches independently authored 4x4 opaque-red square");
            check(d.composite_pixel(x, y) == wanted,
                  "positive inherited Face whole renderer and individual sample agree");
        }
}
void colored_face() {
    for (int bits : {32, 64}) {
        const auto input = colored_source(bits);
        Document doc(input);
        const auto r = execute_joint_line(doc, settings(), false, Rect{0, 0, 2, 2});
        check(r.handled && r.performed && r.storage_changed && r.history_recorded && !doc.data.has_unrendered_content(),
              "actual public ordinary Region closure produces a supported colored bounded Face");
        colored_pixels(doc.data, bits);
        const auto output = encode_cel(doc.data);
        const auto a = decode_vector_paint_archive(doc.data.layers[0]);
        check(std::ranges::count_if(a.base.models, [](const auto& m) { return m.value.flags == 0x41; }) == 1,
              "colored Face producer uses native ordinary0x41 connector");
        check(a.faces.size() == 2 && std::ranges::all_of(a.faces,
                                                         [](const auto& f) {
                                                             return f.value.flags == 1 &&
                                                                    f.value.color == 0xffff00000000ffffull;
                                                         }),
              "ordinary topology converter inherits same-owner opaque-red Face material and keeps source consumer");
        doc.undo();
        check(encode_cel(doc.data) == encode_cel(input), "colored closure one Undo restores every source field");
        doc.redo();
        check(encode_cel(doc.data) == output, "colored closure one Redo restores all twelve pools and ownership lists");
        const auto reopened = decode_cel(output);
        check(encode_cel(reopened) == output, "colored producer complete CEL save/reopen exact roundtrip");
        colored_pixels(reopened, bits);
        const auto path =
            std::filesystem::temp_directory_path() / ("retas-joint-region-colored-" + std::to_string(bits) + ".cel");
        doc.save(path, SavePolicy::LegacyCanonical);
        const auto loaded = decode_cel(read_file(path));
        std::filesystem::remove(path);
        colored_pixels(loaded, bits);
    }
}

void publication() {
    auto input = document_literal(64);
    Document history(input);
    history.data.trailing = Bytes(512 * 1024, 0x81);
    history.transact("older", [&](DocumentData& d) { d.trailing = input.trailing; }, HistorySelection::PreserveCurrent);
    forbidden = 512 * 1024;
    observed = false;
    const auto r = execute_joint_line(history, settings(), false, Rect{0, 0, 1, 1});
    forbidden = 0;
    check(r.history_recorded && !observed, "Paint publication never clones unrelated old Undo storage");
    history.undo();
    check(encode_cel(history.data) == encode_cel(input), "new cut history restores current owner");
    history.undo();
    check(history.data.trailing.size() == 512 * 1024, "old large Undo content stays reachable");
    auto source = input_literal();
    source.outer_suffix = Bytes(5003, 0xab);
    input.layers[0] = owner_literal(source, 64);
    Document late(input);
    late.commit(late.data, "old redo", HistorySelection::PreserveCurrent);
    late.undo();
    late.set_region_selection(rectangle_selection({0, 0, 1, 1}));
    JointLineSession pending(late, settings(), false);
    const auto before = encode_cel(late.data);
    const auto h = late.data.layers[0].runtime_vector_high_water;
    std::stop_source stop;
    watched = late.data.layers[0].specific.size();
    copies = 0;
    stop_on_copy = 4;
    allocation_stop = &stop;
    const auto cancelled = pending.finish(stop.get_token());
    watched = stop_on_copy = 0;
    allocation_stop = nullptr;
    check(stop.stop_requested() && copies == 4 && cancelled.cancelled && !cancelled.storage_changed &&
              !cancelled.history_recorded && encode_cel(late.data) == before &&
              late.data.layers[0].runtime_vector_high_water == h && !late.can_undo() && late.can_redo(),
          "stop during final transaction rollback-copy discards private cut and preserves old Redo/H");
    Document failed(input);
    failed.commit(failed.data, "old redo", HistorySelection::PreserveCurrent);
    failed.undo();
    failed.set_region_selection(rectangle_selection({0, 0, 1, 1}));
    JointLineSession rejection(failed, settings(), false);
    const auto fail_before = encode_cel(failed.data);
    watched = failed.data.layers[0].specific.size();
    copies = 0;
    fail_on_copy = 4;
    const auto denied = rejection.finish();
    watched = fail_on_copy = 0;
    check(copies == 4 && !denied.handled && !denied.history_recorded && !denied.storage_changed && !failed.can_undo() &&
              failed.can_redo() && encode_cel(failed.data) == fail_before,
          "final transaction rollback allocation failure preserves source and existing Redo");
    auto with_suffix = document_literal(64);
    auto padded = input_literal();
    padded.outer_suffix.resize(8ull * 1024 * 1024 + 1, 0x55);
    with_suffix.layers[0] = owner_literal(padded, 64);
    Document huge(with_suffix);
    forbidden = with_suffix.layers[0].specific.size();
    observed = false;
    bool rejected{};
    try {
        JointLineSession session(huge, settings(), false);
    } catch (const std::bad_alloc&) {
        rejected = true;
    }
    forbidden = 0;
    check(rejected && observed && !huge.can_undo() && huge.data.layers[0].specific == with_suffix.layers[0].specific,
          "an allocation failure while freezing the owner preserves the complete original");
    JointLineSession retry(huge, settings(), false);
    retry.cancel();
    check(!huge.can_undo() && huge.data.layers[0].specific == with_suffix.layers[0].specific,
          "a retry can capture and cancel a layer with a large suffix");
    Document mask_limit(document_literal(32));
    RegionSelection scope;
    scope.state = SelectionLayerState::Mask;
    scope.bounds = {0, 0, 1, 1};
    scope.carrier_size = {8192, 4097};
    auto shared = std::make_shared<BinaryMask>(8192, 4097);
    shared->set(0, 0);
    scope.mask = shared;
    mask_limit.set_region_selection(scope);
    JointLineSession held(mask_limit, settings(), false);
    shared->set(8191, 4096);
    check(held.finish().stale && !mask_limit.can_undo(),
          "a mutation of the last row in the captured mask prevents publication");
    Document save(document_literal(64));
    check(execute_joint_line(save, settings(), false, Rect{0, 0, 1, 1}).history_recorded,
          "save test uses actual public command");
    const auto path = std::filesystem::temp_directory_path() / "retas-joint-region-contract.cel";
    save.save(path, SavePolicy::LegacyCanonical);
    const auto reopened = decode_cel(read_file(path));
    std::filesystem::remove(path);
    check(encode_cel(reopened) == encode_cel(document_literal(64, true)),
          "actual filesystem CEL save/load equals complete independent split literal");
    blank(reopened, 64);
}

void metadata_budget() {
    for (int mode = 0; mode < 3; ++mode) {
        Document d(document_literal(32));
        d.commit(d.data, "old redo", HistorySelection::PreserveCurrent);
        d.undo();
        d.data.layers[0].common.name.resize(65ull * 1024 * 1024, 0xa7);
        if (mode == 0)
            d.data.layers[0].planes[0].common.flags[0] = 1;
        if (mode == 1)
            d.data.layers[0].planes[0].common.flags[1] = 0;
        if (mode == 2)
            d.data.layers[0].planes[0].common.opacity_mode = 4;
        const auto source = d.data.layers[0].specific;
        forbidden = d.data.layers[0].common.name.size();
        observed = false;
        const auto r = execute_joint_line(d, settings(), false, Rect{0, 0, 1, 1});
        forbidden = 0;
        check(
            !r.handled && !r.storage_changed && !r.history_recorded && !observed &&
                d.data.layers[0].specific == source && !d.can_undo() && d.can_redo(),
            "unsupported Paint caller state rejects before generic Document/Revision clone regardless of large metadata");
    }
    for (int kind = 0; kind < 5; ++kind) {
        Document doc(document_literal(32));
        doc.commit(doc.data, "old redo", HistorySelection::PreserveCurrent);
        doc.undo();
        const auto source = doc.data.layers[0].specific;
        const auto h = doc.data.layers[0].runtime_vector_high_water;
        const auto bytes = std::size_t(32749);
        Bytes* payload{};
        if (kind == 0)
            payload = &doc.data.layers[0].common.name;
        if (kind == 1)
            payload = &doc.data.layers[0].planes[0].common.suffix;
        if (kind == 2)
            payload = &doc.data.layers[0].opaque_record;
        if (kind == 3)
            payload = &doc.data.trailing;
        if (kind == 4) {
            doc.data.layers.push_back(Layer{});
            doc.data.layers.back().planes.push_back(Plane{});
            payload = &doc.data.layers.back().planes[0].opaque_record;
        }
        payload->resize(bytes, 0xa5);
        const auto address = payload->data();
        const auto intact = [&] {
            return payload->data() == address && payload->size() == bytes && doc.data.layers[0].specific == source &&
                   doc.data.layers[0].runtime_vector_high_water == h && !doc.can_undo() && doc.can_redo();
        };
        // The direct and capture APIs only need the active layer. A document
        // transaction also freezes the rest of the current drawing.
        if (kind < 3) {
            forbidden = bytes;
            observed = false;
            const auto direct = apply_joint_line(doc.data, settings(), false, Rect{0, 0, 1, 1});
            forbidden = 0;
            check(!direct.handled && !direct.storage_changed && observed && intact(),
                  "allocation failure in the direct operation leaves the owner intact");
        }
        forbidden = bytes;
        observed = false;
        const auto executed = execute_joint_line(doc, settings(), false, Rect{0, 0, 1, 1});
        forbidden = 0;
        check(!executed.handled && !executed.storage_changed && !executed.history_recorded && observed && intact(),
              "document snapshot failure preserves the redo branch");
        forbidden = bytes;
        observed = false;
        const auto menu = execute_joint_line_menu(doc, settings(), false);
        forbidden = 0;
        check(!menu.handled && !menu.storage_changed && !menu.history_recorded && observed && intact(),
              "menu snapshot failure leaves every current record intact");
        forbidden = bytes;
        observed = false;
        bool rejected{};
        try {
            JointLineSession pending(doc, settings(), false);
        } catch (const std::bad_alloc&) {
            rejected = true;
        }
        forbidden = 0;
        check(rejected == (kind < 3) && observed == rejected && intact(),
              "a held tool copies active metadata and borrows unrelated layers");
    }
}

void atomic_cases() {
    for (int kind = 0; kind < 12; ++kind) {
        Document doc(document_literal(32));
        doc.set_region_selection(rectangle_selection({0, 0, 1, 1}));
        JointLineSession session(doc, settings(), false);
        if (kind == 0)
            doc.set_region_selection(rectangle_selection({1, 1, 1, 1}));
        if (kind == 1) {
            auto a = doc.region_selection;
            doc.set_region_selection(rectangle_selection({1, 1, 1, 1}));
            doc.set_region_selection(a);
        }
        if (kind == 2)
            doc.data.layers[0].runtime_vector_high_water[0] = 60;
        if (kind == 3)
            doc.data.layers[0].specific.back() ^= 1;
        if (kind == 4)
            doc.data.layers[0].planes[1].common.flags[2] ^= 1;
        if (kind == 5)
            doc.data.layers[0].common.x = 2;
        if (kind == 6)
            doc.data.base.dpi = 200;
        if (kind == 7)
            doc.data.layers[0].planes[0].specific.push_back(99);
        if (kind == 8)
            doc.data.layers[0].current_plane = 1;
        if (kind == 9)
            doc.data.layers[0].common.position[0].value = -0.0;
        if (kind == 10)
            doc.data.layers[0].opaque_record = {99};
        if (kind == 11)
            doc.data.layers[0].planes[0].opaque_record = {99};
        const auto source = encode_cel(doc.data);
        const auto r = session.finish();
        check(!r.handled && r.stale && !r.history_recorded && encode_cel(doc.data) == source && !doc.can_undo(),
              "changed source/selection/H/target rejects atomically before publication");
    }
    {
        Document d(document_literal(32));
        auto mask = std::make_shared<BinaryMask>(8, 8);
        mask->set(0, 0);
        RegionSelection sel;
        sel.state = SelectionLayerState::Mask;
        sel.bounds = {0, 0, 1, 1};
        sel.carrier_size = {8, 8};
        sel.mask = mask;
        d.set_region_selection(sel);
        JointLineSession frozen(d, settings(), false);
        mask->set(0, 0, false);
        const auto before = encode_cel(d.data);
        const auto r = frozen.finish();
        check(!r.handled && r.stale && !d.can_undo() && encode_cel(d.data) == before,
              "mutable external alias cannot change a captured Session mask unnoticed");
    }
    Document doc(document_literal(32));
    auto before = encode_cel(doc.data);
    JointLineSession session(doc, settings(), false);
    std::stop_source stop;
    stop.request_stop();
    const auto r = session.finish(stop.get_token());
    check(r.cancelled && !r.storage_changed && !doc.can_undo() && encode_cel(doc.data) == before,
          "pre-cancelled captured Session preserves source and history");
    auto result = execute_joint_line(doc, settings(), false, Rect{0, 0, 1, 1});
    check(result.history_recorded, "prepare existing Undo/Redo history");
    doc.undo();
    before = encode_cel(doc.data);
    auto bad = settings();
    bad.gap_px = 4096;
    result = execute_joint_line(doc, bad, false, Rect{0, 0, 1, 1});
    check(!result.handled && !result.history_recorded && doc.can_redo() && encode_cel(doc.data) == before,
          "squared-distance budget/domain rejection preserves Redo");
    result = execute_joint_line(doc, settings(), false, Rect{0, 0, 1, 1}, nullptr, {}, stop.get_token());
    check(result.cancelled && doc.can_redo() && encode_cel(doc.data) == before,
          "cancelled public execute preserves Redo and storage");
    for (int kind = 0; kind < 6; ++kind) {
        auto d = document_literal(32);
        if (kind == 0)
            d.layers[0].family = 0x20900000;
        if (kind == 1)
            d.layers[0].planes[0].common.opacity_mode = 4;
        if (kind == 2)
            d.layers[0].common.resolution = 200;
        if (kind == 3)
            d.layers[0].planes[1].specific = {1};
        if (kind == 4)
            d.layers[0].common.opacity = 70;
        if (kind == 5)
            d.layers[0].planes[1].opaque = true;
        const auto old = encode_cel(d);
        result = apply_joint_line(d, settings(), false, Rect{0, 0, 1, 1});
        check(!result.handled && !result.storage_changed && encode_cel(d) == old,
              "unsupported source/consumer metadata is rejected before public publication");
    }
    auto d = document_literal(32);
    for (auto& p : d.layers[0].planes)
        p.common.flags[2] = 0;
    before = encode_cel(d);
    result = apply_joint_line(d, settings(), false, Rect{0, 0, 1, 1});
    check(result.handled && !result.storage_changed && encode_cel(d) == before,
          "no actual marked native sibling is a no-op");
    auto m = std::make_shared<BinaryMask>(8, 8);
    RegionSelection sel;
    sel.state = SelectionLayerState::VectorIndicated;
    sel.bounds = {0, 0, 1, 1};
    sel.carrier_size = {8, 8};
    sel.mask = m;
    doc = Document(document_literal(32));
    doc.set_region_selection(sel);
    before = encode_cel(doc.data);
    result = execute_joint_line_menu(doc, settings(), false);
    check(result.handled && !result.storage_changed && !doc.can_undo() && encode_cel(doc.data) == before,
          "empty actual state4 mask cannot be fabricated into a rectangular scope");
    sel.mask.reset();
    doc.set_region_selection(sel);
    result = execute_joint_line_menu(doc, settings(), false);
    check(!result.handled && encode_cel(doc.data) == before, "state4 absent carrier is explicit unsupported input");
}
}  // namespace
void* operator new(std::size_t n) {
    if (forbidden && n == forbidden) {
        observed = true;
        throw std::bad_alloc();
    }
    if (watched && n == watched) {
        ++copies;
        if (allocation_stop && copies == stop_on_copy)
            allocation_stop->request_stop();
        if (copies == fail_on_copy)
            throw std::bad_alloc();
    }
    if (auto p = std::malloc(n ? n : 1))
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
int main() {
    try {
        for (unsigned family : {0x21200000u, 0x20800000u}) {
            owner_family = family;
            cut_literal();
            stale_outer_box();
            selected_sessions();
            mask_extent_fallback();
            translated_scope();
            ordinary_special();
            colored_face();
            publication();
            metadata_budget();
            atomic_cases();
        }
        std::cout << "PASS " << checks << " Paint/Select Region JointLine contracts\n";
        return 0;
    } catch (const std::exception& e) {
        forbidden = watched = fail_on_copy = 0;
        allocation_stop = nullptr;
        std::cerr << "FAIL after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
