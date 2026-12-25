#include "vector_load_expectations.hpp"
#include "retas/capacity.hpp"
#include "../src/vector/edit/vector_line_detach.hpp"
#include <iostream>
using namespace retas;
using namespace retas::vector_graph_detail;
using namespace retas::vector_line_detail;
namespace {
int checks{};
void check(bool value, const char* text) {
    ++checks;
    if (!value)
        throw std::runtime_error(text);
}
void ids(Writer& w, const std::vector<int>& list) {
    w.i32(int(list.size()));
    for (auto id : list)
        w.i32(id);
}
Bytes line_owner(bool vertex, const std::vector<int>& list, bool peer = false) {
    Writer out;
    if (vertex) {
        Writer topology, line;
        ids(topology, peer ? std::vector<int>{6, 7} : std::vector<int>{0, 1, 2, 3, 4, 5});
        ids(topology, peer ? std::vector<int>{3} : std::vector<int>{0, 1, 2});
        topology.u8(0xe1);
        ids(line, list);
        line.u8(0xe2);
        out.section(topology.data);
        out.section(line.data);
    } else
        ids(out, list);
    out.u8(0xe3);
    return out.data;
}
struct State {
    VectorPaintArchive paint;
    Layer layer;
    std::map<int, std::size_t> planes{{5, 2}, {7, 1}};
    std::uint64_t wire{4096}, nodes{100}, refs{100}, storage{}, work{};
    Editor editor(std::stop_token stop = {}) {
        return {paint.base, &paint, layer, BorderOwnerTag{}, wire, nodes, refs, storage, work, stop};
    }
};
State fixture(bool vertex, bool reverse = false) {
    State s;
    auto& a = s.paint.base;
    a.high_water = {7, 7, 3, 3, 7, 7};
    s.paint.face_high_water.fill(-1);
    for (int i = 0; i < 4; ++i) {
        a.vertices.push_back({2 * i, {32 * i, 0, {i}}, {std::uint8_t(0xa0 + i)}});
        a.vertices.push_back({2 * i + 1, {32 * i + 16, 0, {i}}, {std::uint8_t(0xa4 + i)}});
        a.scales.push_back({2 * i, {0x3f800000, 0}, {0xbb}});
        a.scales.push_back({2 * i + 1, {0x40000000, 0x3f800000}, {0xbc}});
        a.subcurves.push_back({i, {2 * i, 2 * i + 1, 32 * i + 8, 0, i, {2 * i, 2 * i + 1}}, {std::uint8_t(0xb0 + i)}});
        VectorModelCurve m;
        m.subcurves = {i};
        m.flags = 0x33;
        m.line = i == 3 ? 5 : 7;
        m.target_kinds = {0, 0};
        m.targets = {-1, -1};
        m.crosspoints = {2 * i, 2 * i + 1};
        const int x = i == 3 ? 200 : 40 * i + 10;
        m.scalars = {1000 + i, 2000 + i, 3000 + i, 4000 + i, x, x + 10, x + 21, x + 31};
        a.models.push_back({i, m, {std::uint8_t(0xc0 + i)}});
        for (int lane = 0; lane < 2; ++lane) {
            VectorCrosspoint cp;
            cp.words.fill(0x12340000 + std::uint32_t(2 * i + lane));
            cp.words[0] = cp.words[1] = 0;
            cp.words[4] = cp.words[12] = 32 * i + 16 * lane;
            cp.words[5] = std::uint32_t(-8);
            cp.words[13] = 8;
            a.crosspoints.push_back({2 * i + lane, cp, {std::uint8_t(0xd0 + 2 * i + lane)}});
        }
    }
    VectorLine line;
    line.members = {{0, reverse ? 0 : -3}, {1, reverse ? 11 : 0}, {2, reverse ? -23 : 7}};
    line.half_width_bits = 0x41180000;
    line.color = 0x123456789abcdef0;
    line.archived_bounds = {-999, -999, 9999, 9999};
    a.lines = {{7, line, {0xcc}}};
    line.members = {{3, 1}};
    line.archived_bounds = {222, 333, 444, 555};
    a.lines.insert(a.lines.begin(), {5, line, {0xcd}});
    if (!vertex) {
        s.paint.border.vertices = {0, 1, 2, 3, 4, 5, 6, 7};
        s.paint.border.models = {0, 1, 2, 3};
    }
    s.paint.border.common.resolution = 2304;
    s.paint.border.topology_suffix = {0xed};
    s.paint.border.specific_suffix = {0xee};
    s.layer.family = 0x21200000;
    s.layer.common.width = 32;
    s.layer.common.height = 32;
    s.layer.common.depth = 32;
    s.layer.common.resolution = 144;
    Plane face;
    face.family = 0x22100001;
    face.common.resolution = 2304;
    Writer faces;
    ids(faces, {});
    ids(faces, {});
    ids(faces, {});
    faces.u8(0xef);
    face.specific = faces.data;
    s.layer.planes.push_back(face);
    Plane own;
    own.family = vertex ? 0x21210001 : 0x21110001;
    own.common.resolution = 2304;
    own.specific = line_owner(vertex, {7});
    s.layer.planes.push_back(own);
    own.specific = line_owner(vertex, {5}, true);
    s.layer.planes.push_back(own);
    return s;
}
DocumentData document(const State& s) {
    auto d = make_document(32, 32, 1);
    d.layers[0] = s.layer;
    d.layers[0].specific = encode_vector_paint_archive(s.paint);
    return d;
}
State expected(const State& source, int target) {
    auto s = source;
    auto& a = s.paint.base;
    auto& source_line = record(a.lines, 7).value;
    a.models[std::size_t(target)].value.line = -1;
    if (target == 1) {
        VectorLine fresh;
        fresh.members = {source_line.members[2]};
        fresh.half_width_bits = 0x41180000;
        fresh.color = 0x123456789abcdef0;
        fresh.archived_bounds = {90, 100, 111, 121};
        source_line.members.resize(1);
        source_line.archived_bounds = {10, 20, 31, 41};
        a.models[2].value.line = 0;
        a.lines.insert(a.lines.begin(), {0, fresh, {}});
        s.planes.emplace(0, 1);
        s.layer.planes[1].specific = line_owner(s.layer.planes[1].family == 0x21210001, {0, 7});
    } else {
        source_line.members.erase(source_line.members.begin() + target);
        source_line.archived_bounds = target == 0 ? VectorBounds{50, 60, 111, 121} : VectorBounds{10, 20, 71, 81};
    }
    return s;
}
}  // namespace
int main() {
    try {
        for (bool vertex : {false, true})
            for (bool reverse : {false, true})
                for (int target : {0, 1, 2}) {
                    auto s = fixture(vertex, reverse);
                    const auto source = s;
                    const auto wanted = expected(source, target);
                    const auto wanted_cel = encode_cel(document(wanted));
                    auto e = s.editor();
                    const auto border = e.owner.vertices;
                    const auto models = e.owner.models;
                    const auto result = detach_model_from_line(e, target, s.planes);
                    check(result.detached && !result.source_released && result.source_line == 7 &&
                              result.created_line == (target == 1 ? 0 : -1),
                          "native head/tail/middle detach returns distinct nullable new-LC identity");
                    check(
                        encode_cel(document(s)) == wanted_cel,
                        "entire detached graph/plane order/cache/style/selectors/pools/suffixes matches independent literal CEL");
                    check(encode_cel(decode_cel(wanted_cel)) == wanted_cel,
                          "full detached Paint and Line-plane graph reopens losslessly");
                    check(e.owner.vertices == border && e.owner.models == models && e.owner.lines.empty() &&
                              s.layer.planes[0].specific == source.layer.planes[0].specific &&
                              s.layer.planes[2].specific == source.layer.planes[2].specific,
                          "Border geometry owner, Face list and other Line plane remain byte exact");
                    check(s.paint.base.high_water[5] == 7 && (target != 1 || s.layer.runtime_vector_high_water[5] == 7),
                          "fresh middle LC uses sparse lowest slot without changing retained pool H");
                    check(s.nodes == source.nodes + (target == 1) && s.refs == source.refs - 1 + (target == 1) &&
                              e.topology_changed,
                          "member/owner allocation accounting matches actual graph lifecycle");
                }
        {
            auto s = fixture(false);
            auto e = s.editor();
            e.owner.lines = {7};
            auto temporary = std::vector<int>{7};
            const auto result = detach_model_from_line(e, 1, s.planes, &e.owner.lines);
            if (result.created_line >= 0)
                temporary.push_back(result.created_line);
            check(e.owner.lines == std::vector<int>{0, 7} && temporary == std::vector<int>{7, 0},
                  "scratch real owner insert-before differs from caller nullable-newLC pointer-array append");
            check(s.planes == std::map<int, std::size_t>{{0, 1}, {5, 2}, {7, 1}},
                  "scratch and persistent consumers share actual Line-plane map updates");
        }
        {
            auto s = fixture(false);
            auto e = s.editor();
            e.line(7).half_width_bits = 0x7fc12345;
            e.line(7).color = 0x0102030405060708;
            detach_model_from_line(e, 1, s.planes);
            check(e.line(0).half_width_bits == 0x7fc12345 && e.line(0).color == 0x0102030405060708,
                  "fresh LC copies raw width/color bits without interpreting inactive style");
        }
        {
            auto s = fixture(false);
            auto& a = s.paint.base;
            auto& l = record(a.lines, 7).value;
            l.members = {{1, -17}};
            a.models[0].value.line = a.models[2].value.line = -1;
            auto e = s.editor();
            const auto result = detach_model_from_line(e, 1, s.planes);
            check(result.detached && result.source_released && result.created_line == -1 && e.model(1).line == -1 &&
                      a.lines.size() == 1 && a.lines[0].index == 5 && !s.planes.contains(7),
                  "last-member detach soft-releases LC only, with no newLC pointer result");
            auto wanted = fixture(false);
            record(wanted.paint.base.lines, 7).value.members = {{1, -17}};
            wanted.paint.base.models[0].value.line = wanted.paint.base.models[1].value.line =
                wanted.paint.base.models[2].value.line = -1;
            wanted.paint.base.lines.erase(wanted.paint.base.lines.begin() + 1);
            wanted.layer.planes[1].specific = line_owner(false, {});
            check(encode_cel(document(s)) == encode_cel(document(wanted)) && s.paint.base.vertices.size() == 8 &&
                      s.paint.base.models.size() == 4 && s.paint.base.crosspoints.size() == 8,
                  "singleton removal preserves MC/SC/CP/width geometry and every unrelated saved field");
            check(a.high_water[5] == 7 && s.layer.runtime_vector_high_water[5] == 7 && s.nodes == 99 && s.refs == 98,
                  "high sparse LC release preserves native H when cursor is already below released id");
        }
        {
            auto s = fixture(false);
            auto& a = s.paint.base;
            a.lines.erase(a.lines.begin());
            a.lines[0].index = 0;
            a.lines[0].value.members = {{1, 1}};
            for (auto& m : a.models)
                m.value.line = -1;
            a.models[1].value.line = 0;
            a.high_water[5] = 0;
            s.planes = {{0, 1}};
            s.layer.planes[1].specific = line_owner(false, {0});
            s.layer.planes[2].specific = line_owner(false, {}, true);
            auto e = s.editor();
            const auto result = detach_model_from_line(e, 1, s.planes);
            check(result.source_released && a.high_water[5] == -1 && s.layer.runtime_vector_high_water[5] == -1 &&
                      a.lines.empty() && s.planes.empty(),
                  "last highest LC releases H only in cursor-lowering branch");
            const int fresh = e.create(a.lines, 5, VectorLine{});
            check(fresh == 0 && a.high_water[5] == 0,
                  "same Editor allocator reuses released LC slot in the next native lifecycle step");
        }
        {
            auto s = fixture(false);
            auto e = s.editor();
            e.model(1).line = -1;
            e.line(7).members = {{0, -3}, {2, 7}};
            const auto before = encode_cel(document(s));
            const auto result = detach_model_from_line(e, 1, s.planes);
            check(!result.detached && result.source_line == -1 && encode_cel(document(s)) == before &&
                      !e.topology_changed,
                  "null sourceLC gate leaves graph and owner untouched");
        }
        {
            auto s = fixture(false);
            auto e = s.editor();
            const auto before = encode_cel(document(s));
            e.model(3).line = 7;
            const auto result = detach_model_from_line(e, 3, s.planes);
            check(!result.detached && !result.source_released && result.created_line == -1 && e.model(3).line == 7 &&
                      !e.topology_changed,
                  "missing MC member returns native null with no line pointer/cache rewrite");
            e.model(3).line = 5;
            check(encode_cel(document(s)) == before,
                  "missing-member path leaves every other pool/owner/cache bit unchanged");
        }
        for (int mode : {0, 1, 2}) {
            auto s = fixture(false);
            auto e = s.editor();
            if (mode == 0)
                s.planes[7] = 0;
            else if (mode == 1)
                s.planes.erase(7);
            std::vector<int> mirror{5, 7};
            const auto before = encode_cel(document(s));
            bool rejected{};
            try {
                detach_model_from_line(e, 1, s.planes, mode == 2 ? &mirror : nullptr);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && encode_cel(document(s)) == before && !e.topology_changed,
                  "Face/missing/stale actual LC-owner rejection precedes graph mutation");
        }
        {
            auto s = fixture(false);
            const auto before = encode_cel(document(s));
            std::stop_source stop;
            stop.request_stop();
            auto e = s.editor(stop.get_token());
            bool rejected{};
            try {
                detach_model_from_line(e, 1, s.planes);
            } catch (const std::exception&) {
                rejected = true;
            }
            check(rejected && encode_cel(document(s)) == before && !e.topology_changed,
                  "pre-cancelled detach publishes no graph or runtime pool change");
        }
        {
            auto s = fixture(false);
            // One more line record needs 128 bytes in the 32-bit section.
            s.wire = capacity::section - 127;
            const auto before = encode_cel(document(s));
            auto e = s.editor();
            bool rejected{};
            try {
                detach_model_from_line(e, 1, s.planes);
            } catch (const std::length_error&) {
                rejected = true;
            }
            check(rejected && encode_cel(document(s)) == before && !e.topology_changed &&
                      !s.layer.runtime_vector_high_water[5],
                  "wire budget rejects middle LC allocation before any persistent pool/owner publication");
        }
        for (int mode : {0, 1}) {
            auto s = fixture(false);
            auto e = s.editor();
            if (mode == 0)
                e.line(7).members.push_back({1, 0});
            else
                e.line(7).members = {{0, 1}, {1, 1}, {0, 1}, {2, 1}};
            e.owner.lines = {7};
            s.layer.runtime_vector_high_water[5] = 12;
            (void)e.allocator(s.paint.base.lines, 5);
            (void)e.allocator(s.paint.base.crosspoints, 4);
            const auto before = encode_cel(document(s));
            check(encode_cel(decode_cel(before)) == retas_test::load_expectation::file(before),
                  "repeated target/peer detach inputs are codec-valid complete archives");
            const auto planes = s.planes;
            const auto runtime = s.layer.runtime_vector_high_water;
            const auto owner_vertices = e.owner.vertices, owner_models = e.owner.models, owner_lines = e.owner.lines;
            const std::array counters{s.wire, s.nodes, s.refs, s.storage, s.work};
            const auto line_slots = *e.slots[5], cp_slots = *e.slots[4];
            bool rejected{};
            try {
                detach_model_from_line(e, 1, s.planes, &e.owner.lines);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected && encode_cel(document(s)) == before && !e.topology_changed,
                  "repeated target or split-straddling peer rejects before any graph/Plane edit");
            check(s.planes == planes && s.layer.runtime_vector_high_water == runtime &&
                      e.owner.vertices == owner_vertices && e.owner.models == owner_models &&
                      e.owner.lines == owner_lines,
                  "repeated-member admission preserves map, all owner lanes and runtime H");
            check(std::array{s.wire, s.nodes, s.refs, s.storage, s.work} == counters &&
                      e.slots[5]->live == line_slots.live && e.slots[5]->cursor == line_slots.cursor &&
                      e.slots[5]->high == line_slots.high && e.slots[4]->live == cp_slots.live &&
                      e.slots[4]->cursor == cp_slots.cursor && e.slots[4]->high == cp_slots.high,
                  "repeated-member admission preserves all counters and already-initialized LC/CP cursors");
        }
        std::cout << checks << " vector Line detach checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
