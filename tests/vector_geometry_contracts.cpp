#include "retas/vector_geometry.hpp"
#include "vector_joint_line_fixture.hpp"

#include <iostream>
#include <stdexcept>

namespace {
using namespace retas;
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
Bytes literal(const char* text) {
    Bytes result;
    int high = -1;
    for (; *text; ++text) {
        const auto c = *text;
        int value = -1;
        if (c >= '0' && c <= '9')
            value = c - '0';
        else if (c >= 'a' && c <= 'f')
            value = c - 'a' + 10;
        if (value < 0)
            continue;
        if (high < 0)
            high = value;
        else {
            result.push_back(std::uint8_t(high * 16 + value));
            high = -1;
        }
    }
    if (high >= 0)
        throw std::runtime_error("Odd literal fixture");
    return result;
}
using Records = std::array<std::vector<std::pair<std::int32_t, Bytes>>, 6>;
Records records() {
    // Typed payloads are literal wire words, independently of the new codec.
    return {
        {{{0, literal("00000002 00000003 00000001 00000000 a1")},
          {1, literal("00000008 00000003 00000001 00000000 a2")}},
         {{0, literal("3f800000 3f400000 b1")},
          {1, literal("40000000 3f000000 b2")},
          {2, literal("40400000 3e800000 b3")}},
         {{0, literal("00000000 00000001 00000004 00000007 00000000 00000003 00000000 00000001 00000002 c1")}},
         {{0,
           literal(
               "00000001 00000000 00000000 00000000 00000000 ffffffff 00000002 fffffffe 7fffffff 7fffffff 80000000 80000000 7fffffff 7fffffff 80000000 80000000 ffffffff fffffffe d1")}},
         {{0,
           literal(
               "00000001 00000002 7fc01234 80000000 00000003 00000004 00000005 00000006 00000007 00000008 00000009 0000000a 0000000b 0000000c e1")}},
         {{0,
           literal("00000001 00000000 00000001 40000000 12345678 9abcdef0 7fffffff 7fffffff 80000000 80000000 f1")}}}};
}
Layer fixture(const Records& records) {
    Writer header, bodies, outer;
    for (const auto& pool : records) {
        std::int32_t maximum = -1;
        for (const auto& [index, bytes] : pool)
            maximum = std::max(maximum, index);
        header.i32(maximum);
    }
    header.raw(Bytes{0xaa});
    for (const auto& pool : records) {
        Writer body;
        for (const auto& [index, bytes] : pool) {
            body.i32(index);
            body.section(bytes);
        }
        bodies.section(body.data);
    }
    bodies.raw(Bytes{0xbb});
    outer.section(header.data);
    outer.section(bodies.data);
    outer.raw(Bytes{0xcc});
    Layer layer;
    layer.family = 0x22100000;
    layer.specific = outer.data;
    Plane plane;
    plane.family = 0x21110001;
    plane.specific = literal("00000001 00000000 93");
    layer.planes.push_back(plane);
    return layer;
}
void put(Bytes& bytes, std::size_t offset, std::uint32_t value) {
    for (unsigned i = 0; i < 4; ++i)
        bytes.at(offset + i) = std::uint8_t(value >> ((3 - i) * 8));
}
template <class F> void rejects(F operation, const char* message) {
    bool threw = false;
    try {
        operation();
    } catch (const std::exception&) {
        threw = true;
    }
    check(threw, message);
}
}  // namespace
namespace {
void native_drawing_parent() {
    for (unsigned family : {0x22100000u, 0x24400000u})
        for (int null_word : {-1, -2}) {
            auto linked = joint_oracle::cases.front().source;
            const auto& owner = linked.lines.back();
            const int model_id = owner.members.front()[0], line_id = owner.id;
            const auto packet = [&](const joint_oracle::Graph& g) {
                auto bytes = joint_oracle::fixture(g, 32, family);
                std::copy_n("CDGA", 4, bytes.begin());
                return bytes;
            };
            const auto original = packet(linked);
            auto missing = linked;
            std::ranges::find(missing.models, model_id, &joint_oracle::Model::id)->line = null_word;
            const auto bytes = packet(missing);
            check(original != bytes, "fixture must differ in its saved MC parent");
            auto loaded = decode_cel(bytes);
            const auto good = decode_cel(original);
            const auto a = decode_vector_line_archive(loaded.layers.front());
            const auto m = std::ranges::find(a.models, model_id, &VectorPoolRecord<VectorModelCurve>::index);
            check(m != a.models.end() && m->value.line == line_id, "LC load restores the model parent");
            check(loaded.layers.front().specific == good.layers.front().specific,
                  "restored drawing and original have the same six-pool geometry");
            check(encode_cel(loaded, SavePolicy::ExactRaw, true) == bytes,
                  "ExactRaw retains the missing-parent wire word");
            check(encode_cel(loaded, SavePolicy::LegacyCanonical) == encode_cel(good, SavePolicy::LegacyCanonical),
                  "normal saving writes the live model parent");
            auto standalone = loaded.layers.front();
            standalone.specific = joint_oracle::owner(missing);
            rejects([&] { (void)decode_vector_line_archive(standalone); },
                    "standalone typed codec preserves its strict parent contract");
            auto orphan = missing;
            auto& list = orphan.lines.back().members;
            std::erase_if(list, [&](const auto& member) { return member[0] == model_id; });
            auto detached = decode_cel(packet(orphan));
            auto loose = decode_vector_line_archive(detached.layers.front());
            const auto inactive = std::ranges::find(loose.models, model_id, &VectorPoolRecord<VectorModelCurve>::index);
            check(inactive != loose.models.end() && inactive->value.line < 0,
                  "a negative parent without an LC claim remains unowned");
            if (null_word == -1) {
                auto stale = linked;
                auto other = std::ranges::find_if(stale.lines, [&](const auto& l) { return l.id != line_id; });
                check(other != stale.lines.end(), "fixture has a distinct live LC");
                auto model = std::ranges::find(stale.models, model_id, &joint_oracle::Model::id);
                model->line = other->id;
                const auto stale_input = packet(stale);
                const auto resolved = decode_cel(stale_input);
                check(resolved.layers.front().specific == good.layers.front().specific &&
                          encode_cel(resolved, SavePolicy::ExactRaw, true) == stale_input,
                      "the unique member list supersedes an earlier live parent");
                model->line = stale.high_water[5] + 1;
                auto invalid = decode_cel(packet(stale));
                rejects([&] { (void)decode_vector_line_archive(invalid.layers.front()); },
                        "a missing positive parent cannot be resolved at MC load");
            }
            auto second = missing.lines.back();
            second.id = ++missing.high_water[5];
            missing.lines.push_back(second);
            auto conflict = decode_cel(packet(missing));
            rejects([&] { (void)decode_vector_line_archive(conflict.layers.front()); },
                    "competing LC claims stay outside drawing activation");
        }
}
}  // namespace
int main() {
    try {
        native_drawing_parent();
        auto wire = records();
        auto layer = fixture(wire);
        const auto original = layer.specific;
        const auto geometry = decode_vector_line_geometry(layer, 0);
        const auto& archive = geometry.archive;
        check(layer.specific == original && !layer.planes[0].raster,
              "decoding does not mutate raw geometry or install a raster");
        check(encode_vector_line_archive(archive) == original,
              "all six typed pools and every suffix survive exact wire replay");
        check(archive.vertices[0].value.subcurves == std::vector<std::int32_t>({0}),
              "renderable isolated endpoint has reciprocal adjacency");
        auto nullable_wire = wire;
        nullable_wire[0][0].second = literal("00000002 00000003 00000003 00000000 fffffffe 00000000 a1");
        const auto nullable_layer = fixture(nullable_wire);
        const auto nullable_archive = decode_vector_line_archive(nullable_layer);
        check(nullable_archive.vertices[0].value.subcurves == std::vector<std::int32_t>({0, -2, 0}) &&
                  encode_vector_line_archive(nullable_archive) == nullable_layer.specific,
              "archive preserves ordered duplicate adjacency and noncanonical nullable sentinels");
        rejects([&] { (void)decode_vector_line_geometry(nullable_layer, 0); },
                "unsafe nullable/duplicate adjacency is rejected only by rendering projection");
        check(archive.models[0].value.targets[1] == -2 && archive.models[0].value.target_kinds[1] == 2,
              "nullable tagged targets preserve raw kind and sentinel");
        check(archive.crosspoints[0].value.words[2] == 0x7fc01234 &&
                  archive.crosspoints[0].value.words[3] == 0x80000000,
              "orphan crosspoint raw float bits use exact non-monotonic wire order");
        check(archive.header_suffix == Bytes{0xaa} && archive.body_suffix == Bytes{0xbb} &&
                  archive.layer_suffix == Bytes{0xcc},
              "unknown suffixes stay in their independent wrapper scopes");
        check(geometry.strokes.size() == 1 && geometry.strokes[0].color == 0x123456789abcdef0ULL &&
                  geometry.strokes[0].spans.size() == 1,
              "plane selects its ordered typed line graph and full color");
        const auto& span = geometry.strokes[0].spans[0];
        check(span.start == VectorPoint{2, 3} && span.control == VectorPoint{4, 7} && span.end == VectorPoint{8, 3} &&
                  !span.linear && !span.fixed_width && span.half_width == 2,
              "quadratic endpoints, control, flags and half-width decode without coordinate reinterpretation");
        check(span.round_start && span.round_end, "one-member line has both terminal round caps");
        check(span.width_nodes.size() == 3 && span.width_nodes[0].parameter == 0 &&
                  span.width_nodes[1].parameter == 0.5 && span.width_nodes[2].parameter == 1 &&
                  span.width_nodes[2].scale == 3,
              "effective width parameter endpoints normalize independently of raw retained floats");
        check(archive.scales[0].value.parameter_bits == 0x3f400000 &&
                  archive.scales[2].value.parameter_bits == 0x3e800000,
              "endpoint parameter normalization leaves wire fields unchanged");
        check(span.bounds == VectorBounds{-5, -4, 16, 15},
              "clip bounds derive from geometry and maximum width rather than poisoned archived rectangles");
        for (auto owner : {0x22100000u, 0x24400000u, 0x20000200u})
            for (auto plane : {0x21110001u, 0x21120001u}) {
                auto alias = layer;
                alias.family = owner;
                alias.planes[0].family = plane;
                check(decode_vector_line_geometry(alias, 0).strokes.size() == 1,
                      "base owner and pure-line aliases use the same validated grammar");
            }
        auto changed = wire;
        put(changed[3][0].second, 8, 3);
        auto fixed = decode_vector_line_geometry(fixture(changed), 0).strokes[0].spans[0];
        check(fixed.linear && fixed.fixed_width && fixed.bounds == VectorBounds{-1, 0, 12, 7},
              "flags choose linear geometry and base-width bounds");
        changed = wire;
        put(changed[2][0].second, 8, 2);
        put(changed[2][0].second, 12, 3);
        check(decode_vector_line_geometry(fixture(changed), 0).strokes[0].spans[0].linear,
              "control equal to endpoint forces native linear degeneration");
        changed = wire;
        changed[1].resize(1);
        put(changed[2][0].second, 20, 1);
        changed[2][0].second.resize(28);
        check(decode_vector_line_geometry(fixture(changed), 0).strokes[0].spans[0].width_nodes[0].parameter == 1,
              "single width node ends at one after sequential endpoint normalization");
        changed = wire;
        put(changed[1][0].second, 4, 0x7fc01234);
        put(changed[1][2].second, 4, 0x7f800000);
        check(decode_vector_line_geometry(fixture(changed), 0).strokes[0].spans[0].width_nodes[2].parameter == 1,
              "overwritten endpoint parameters do not poison effective geometry");
        changed = wire;
        changed[5][0].second = literal(
            "00000002 00000000 fffffff9 00000000 00000000 40000000 12345678 9abcdef0 7fffffff 7fffffff 80000000 80000000 f1");
        const auto repeated = decode_vector_line_geometry(fixture(changed), 0);
        check(repeated.archive.lines[0].value.members[0].selector == -7 && repeated.strokes[0].spans.size() == 2,
              "same-line pointer-node duplicate and signed selector retain order and full bits");
        check(repeated.strokes[0].spans[0].round_start && !repeated.strokes[0].spans[0].round_end &&
                  repeated.strokes[0].spans[1].round_start && !repeated.strokes[0].spans[1].round_end,
              "nonzero member preserves first/last cap roles while zero swaps their order");
        auto sparse = archive;
        sparse.vertices[0].index = 4095;
        sparse.vertices[1].index = 4096;
        sparse.high_water[0] = 4096;
        sparse.subcurves[0].value.vertex_a = 4095;
        sparse.subcurves[0].value.vertex_b = 4096;
        auto sparse_layer = layer;
        sparse_layer.specific = encode_vector_line_archive(sparse);
        check(decode_vector_line_geometry(sparse_layer, 0).strokes[0].spans[0].start == VectorPoint{2, 3},
              "sparse geometry references resolve across native chunk boundaries without high-water allocation");
        Records empty_records;
        auto empty = fixture(empty_records);
        empty.planes[0].specific = literal("00000000 91");
        check(decode_vector_line_geometry(empty, 0).strokes.empty() &&
                  encode_vector_line_archive(decode_vector_line_archive(empty)) == empty.specific,
              "empty owner pools and empty plane are valid lossless geometry");
        auto open_wire = wire;
        open_wire[0][1].second = literal("00000008 00000003 00000002 00000000 00000001 a2");
        open_wire[0].push_back({2, literal("0000000e 00000003 00000001 00000001 a3")});
        open_wire[2].push_back({1, literal("00000001 00000002 0000000b 00000003 00000000 00000000 c2")});
        open_wire[3][0].second = literal(
            "00000002 00000000 00000001 00000003 00000000 00000000 ffffffff 00000000 ffffffff 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 ffffffff ffffffff d2");
        const auto open_layer = fixture(open_wire);
        const auto open = decode_vector_line_geometry(open_layer, 0);
        check(open.strokes[0].spans.size() == 2 && open.strokes[0].spans[0].end == open.strokes[0].spans[1].start,
              "literal open multi-span model with degree-two internal vertex is admitted");
        check(open.strokes[0].spans[0].round_start && !open.strokes[0].spans[0].round_end &&
                  !open.strokes[0].spans[1].round_start && open.strokes[0].spans[1].round_end,
              "open model retains first/terminal cap roles across internal spans");
        check(encode_vector_line_archive(open.archive) == open_layer.specific,
              "open multi-span literal archive replays exact raw suffixes and flags");
        const auto reject_projection = [&](const Records& records, const char* message) {
            const auto candidate = fixture(records);
            const auto decoded = decode_vector_line_archive(candidate);
            check(encode_vector_line_archive(decoded) == candidate.specific,
                  "unsupported attachment retains full lossless archive representation");
            rejects([&] { (void)decode_vector_line_geometry(candidate, 0); }, message);
        };
        changed = open_wire;
        put(changed[2][1].second, 4, 0);
        changed[0][0].second = literal("00000002 00000003 00000002 00000000 00000001 a1");
        reject_projection(changed, "closed model chain is rejected only by projection");
        changed = open_wire;
        put(changed[2][1].second, 0, 0);
        reject_projection(changed, "disconnected model order is rejected only by projection");
        changed = open_wire;
        changed[0][1].second = literal("00000008 00000003 00000001 00000000 a2");
        reject_projection(changed, "incomplete reciprocal interior adjacency rejects");
        changed = open_wire;
        changed[0][1].second = literal("00000008 00000003 00000003 00000000 00000001 00000001 a2");
        reject_projection(changed, "repeated interior adjacency rejects despite legal archive pointer-node duplicates");
        for (auto flags : {0x10u, 0x20u, 0x30u}) {
            changed = open_wire;
            put(changed[3][0].second, 12, flags | 3);
            reject_projection(changed, "retained profile flags reject only geometry projection");
        }
        auto shared = open_wire;
        shared[0].push_back({3, literal("00000014 00000003 00000001 00000002 a4")});
        shared[2].push_back({2, literal("00000002 00000003 00000011 00000003 00000001 00000000 c3")});
        shared[3].push_back(
            {1,
             literal(
                 "00000001 00000002 00000003 00000000 00000000 ffffffff 00000000 ffffffff 00000000 00000000 00000000 00000000 00000000 00000000 00000000 00000000 ffffffff ffffffff d3")});
        shared[5][0].second = literal(
            "00000002 00000000 00000001 00000001 00000001 40000000 12345678 9abcdef0 7fffffff 7fffffff 80000000 80000000 f1");
        shared[0][2].second = literal("0000000e 00000003 00000002 00000001 00000002 a3");
        reject_projection(shared,
                          "shared endpoint between separate model curves rejects pending profile reconstruction");
        changed = shared;
        put(changed[2][2].second, 0, 1);
        changed[0][1].second = literal("00000008 00000003 00000003 00000000 00000001 00000002 a2");
        changed[0][2].second = literal("0000000e 00000003 00000001 00000001 a3");
        reject_projection(changed,
                          "branched interior with three incident subcurves rejects pending profile reconstruction");
        changed = wire;
        Writer expanded_line;
        expanded_line.i32(40000);
        for (int i = 0; i < 40000; ++i) {
            expanded_line.i32(0);
            expanded_line.i32(1);
        }
        expanded_line.raw(std::span<const std::uint8_t>(wire[5][0].second).subspan(12));
        changed[5][0].second = std::move(expanded_line.data);
        const auto expanded_occurrences = decode_vector_line_geometry(fixture(changed), 0);
        check(expanded_occurrences.strokes.size() == 1 && expanded_occurrences.strokes.front().spans.size() == 40000 &&
                  expanded_occurrences.strokes.front().spans.front().width_nodes.size() == 3 &&
                  expanded_occurrences.strokes.front().spans.back().width_nodes.size() == 3,
              "representable repeated model occurrences keep every width profile");
        const auto reject_records = [&](Records bad, const char* message) {
            auto malformed = fixture(bad);
            const auto before = malformed.specific;
            rejects([&] { (void)decode_vector_line_geometry(malformed, 0); }, message);
            check(malformed.specific == before, "failed geometry parse leaves every source byte intact");
        };
        put(changed[5][0].second, 0, 0x7fffffff);
        reject_records(changed, "line member count beyond the record rejects before expansion");
        changed = wire;
        put(changed[0][0].second, 12, 99);
        reject_records(changed, "dead vertex adjacency rejects");
        changed = wire;
        put(changed[2][0].second, 0, 99);
        reject_records(changed, "dead endpoint rejects");
        changed = wire;
        put(changed[2][0].second, 0, 0xfffffffe);
        reject_records(changed, "nullable rendered endpoint rejects");
        changed = wire;
        put(changed[2][0].second, 24, 1);
        reject_records(changed, "duplicate intrusive width list rejects");
        changed = wire;
        auto second = changed[2][0];
        second.first = 1;
        changed[2].push_back(second);
        reject_records(changed, "cross-subcurve width ownership rejects");
        changed = wire;
        put(changed[2][0].second, 16, 0xffffffff);
        reject_records(changed, "subcurve model parent disagreement rejects");
        changed = wire;
        put(changed[3][0].second, 12, 0xffffffff);
        reject_records(changed, "model line parent disagreement rejects");
        changed = wire;
        put(changed[3][0].second, 4, 0xffffffff);
        reject_records(changed, "nonnullable intrusive subcurve member rejects");
        changed = wire;
        put(changed[5][0].second, 4, 0xffffffff);
        reject_records(changed, "nonnullable line model member rejects");
        changed = wire;
        put(changed[3][0].second, 20, 0);
        reject_records(changed, "face tagged target on base-line owner rejects");
        changed = wire;
        put(changed[3][0].second, 64, 0);
        reject_records(changed, "crosspoint-dependent profiles reject explicitly");
        changed = wire;
        put(changed[5][0].second, 12, 0x7fc00000);
        reject_records(changed, "nonfinite half-width rejects");
        changed = wire;
        put(changed[1][1].second, 0, 0x7f800000);
        reject_records(changed, "nonfinite width scale rejects");
        changed = wire;
        put(changed[1][1].second, 4, 0);
        reject_records(changed, "non-monotonic effective width interpolation rejects");
        changed = wire;
        put(changed[0][1].second, 0, 0x7fffffff);
        reject_records(changed, "untrusted coordinate arithmetic overflow rejects");
        changed = wire;
        put(changed[5][0].second, 12, 0x7f7fffff);
        reject_records(changed, "finite but overflowing stroke width rejects");
        changed = wire;
        put(changed[3][0].second, 0, 0x7fffffff);
        reject_records(changed, "oversized model count rejects before allocation");
        changed = wire;
        put(changed[2][0].second, 20, 0xffffffff);
        reject_records(changed, "negative width count rejects");
        changed = wire;
        changed[4][0].second.resize(55);
        reject_records(changed, "truncated orphan crosspoint record rejects");
        changed = wire;
        changed[1].push_back(changed[1][0]);
        reject_records(changed, "duplicate sparse typed index rejects");
        for (std::size_t pool = 0; pool < 6; ++pool) {
            changed = wire;
            changed[pool][0].second.clear();
            reject_records(changed, "truncated record in any typed pool rejects");
        }
        auto malformed = layer;
        malformed.planes.push_back(malformed.planes[0]);
        rejects([&] { (void)decode_vector_line_geometry(malformed, 0); }, "plane-to-line exclusive ownership rejects");
        malformed = layer;
        malformed.specific.push_back(0x42);
        auto replay = decode_vector_line_archive(malformed);
        check(encode_vector_line_archive(replay) == malformed.specific,
              "additional owner-level suffix replays exactly");
        malformed = layer;
        put(malformed.specific, 4, 0xffffffff);
        rejects([&] { (void)decode_vector_line_archive(malformed); }, "live identity above empty high-water rejects");
        malformed = layer;
        malformed.family = 0x21200000;
        rejects([&] { (void)decode_vector_line_archive(malformed); },
                "face extension wrapper is not guessed as base geometry");
        malformed = layer;
        malformed.planes[0].family = 0x21210001;
        rejects([&] { (void)decode_vector_line_geometry(malformed, 0); },
                "vertex-line companion passes are explicitly outside pure-line projection");
        malformed = layer;
        malformed.specific.resize(3);
        rejects([&] { (void)decode_vector_line_archive(malformed); }, "truncated outer framing rejects");
        malformed = layer;
        put(malformed.specific, 0, 0x7fffffff);
        rejects([&] { (void)decode_vector_line_archive(malformed); }, "oversized wrapper length rejects");
        auto bad_archive = archive;
        bad_archive.subcurves[0].value.scales.push_back(0);
        rejects([&] { (void)encode_vector_line_archive(bad_archive); },
                "typed writer rejects newly shared intrusive member");
        bad_archive = archive;
        bad_archive.high_water[0] = -1;
        rejects([&] { (void)encode_vector_line_archive(bad_archive); },
                "typed writer rejects index outside retained high-water");
        std::cout << checks << " vector geometry checks passed (synthetic wire contracts).\n";
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
