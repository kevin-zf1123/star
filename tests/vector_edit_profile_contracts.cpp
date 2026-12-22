#include "../src/vector/vector_edit_profile.hpp"
#include "../src/vector/edit/vector_graph_edit.hpp"
#include <bit>
#include <iostream>
#include <stop_token>
using namespace retas;
namespace {
int checks{};
void check(bool ok, const char* message) {
    ++checks;
    if (!ok)
        throw std::runtime_error(message);
}
VectorLineArchive fixture(bool first, bool variable = false) {
    VectorLineArchive a;
    a.high_water = {2, variable ? 1 : -1, 1, 1, 99, 0};
    const int joint = first ? 0 : 1, other = first ? -32 : 64;
    a.vertices = {{0, {0, 0, first ? std::vector<int>{0, 1} : std::vector<int>{0}}, {}},
                  {1, {32, 0, first ? std::vector<int>{0} : std::vector<int>{0, 1}}, {}},
                  {2, {other, 0, {1}}, {}}};
    a.subcurves = {{0, {0, 1, 16, 0, 0, variable ? std::vector<int>{0, 1} : std::vector<int>{}}, {0xa1}},
                   {1, {joint, 2, other, 0, 1, {}}, {}}};
    VectorModelCurve m;
    m.subcurves = {0};
    m.flags = variable ? 1 : 3;
    m.line = 0;
    m.targets = {-1, -1};
    m.crosspoints = {-1, -1};
    m.scalars = {0, 0, 33, 1, 0, 0, 33, 1};
    a.models = {{0, m, {0xa2}}};
    m.subcurves = {1};
    m.flags = 3;
    a.models.push_back({1, m, {}});
    a.lines = {{0, {{{0, 1}, {1, 1}}, 0x40200000, 0, {0, 0, 65, 1}}, {0xa3}}};
    if (variable)
        a.scales = {{0, {0x3f800000, 0}, {0xa4}}, {1, {0x3f800000, 0x3f800000}, {0xa5}}};
    return a;
}
void singular_crosspoint_words() {
    for (auto profile : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
        for (bool linear : {false, true})
            for (bool sampled : {false, true}) {
                VectorLineArchive a;
                a.high_water = {1, -1, 0, 0, -1, 0};
                a.vertices = {{0, {128, 128, {0}}, {}}, {1, {256, 128, {0}}, {}}};
                a.subcurves = {{0, {0, 1, 256, 128, 0, {}}, {}}};
                VectorModelCurve model;
                model.flags = linear ? 3 : 2;
                model.line = 0;
                model.subcurves = {0};
                model.targets = {-1, -1};
                model.crosspoints = {-1, -1};
                a.models = {{0, model, {}}};
                a.lines = {{0, {{{0, 1}}, 0x41000000, 0xffff000000000000ull, {120, 120, 265, 137}}, {}}};
                Layer layer;
                layer.family = 0x22100000;
                std::uint64_t wire = 512, nodes = 5, refs = 8, storage{}, work{};
                vector_graph_detail::OwnerLists lists(std::vector<int>{0, 1}, std::vector<int>{0}, std::vector<int>{0});
                vector_graph_detail::Editor editor(a, layer, std::move(lists), wire, nodes, refs, storage, work);
                editor.platform = profile;
                const VectorPoint hint{sampled ? 257. : 256., 128.};
                vector_edit_detail::cut_endpoint(a, layer, 0, false, {hint, hint}, wire, nodes, refs, storage, work, {},
                                                 &editor);
                layer.specific = encode_vector_line_archive(a);
                const auto saved = decode_vector_line_archive(layer);
                const auto& words = saved.crosspoints.front().value.words;
                std::array<std::uint32_t, 14> expected{};
                if (sampled) {
                    const unsigned t = linear ? 0 : 0x3f800000u, x = linear ? 128 : 256;
                    expected = {1, 1, t, t, x, 120, 0, 0, 256, 128, 0, 0, x, 136};
                } else {
                    const unsigned offset = profile == StylosInputPlatform::MacI386 ? 0x80000000u : 0u;
                    expected = {3, 3, 0, 0, offset + 256, offset + 128, 0, 0, 0, 0, 0, 0, offset + 256, offset + 128};
                }
                check((saved.models.front().value.flags & 0x20) && words == expected,
                      "native cut record for coincident control and endpoint preserves both lane words");
                vector_edit_detail::retained_endpoint(a, layer, 0, false, wire, nodes, refs, storage, work, {},
                                                      &editor);
                check(a.crosspoints.front().value.words == expected,
                      "refreshing an existing singular endpoint preserves the native lane kinds and coordinates");
                if (sampled && !linear) {
                    a.vertices[1].value.x = 224;
                    a.vertices[1].value.y = 256;
                    a.subcurves.front().value.control_x = 224;
                    a.subcurves.front().value.control_y = 256;
                    a.lines.front().value.half_width_bits = 0x40a00000;
                    const VectorPoint right{225, 256};
                    vector_edit_detail::cut_endpoint(a, layer, 0, false, {right, right}, wire, nodes, refs, storage,
                                                     work, {}, &editor);
                    const auto& diagonal = a.crosspoints.front().value.words;
                    const bool mac = profile == StylosInputPlatform::MacI386;
                    check(diagonal[4] == 228 && diagonal[5] == (mac ? 253u : 252u) &&
                              diagonal[12] == (mac ? 220u : 219u) && diagonal[13] == 259,
                          "each platform rounds its sampled diagonal radius at the native stage");

                    a.vertices[1].value.x = 256;
                    a.vertices[1].value.y = 128;
                    a.subcurves.front().value.control_x = 192;
                    a.subcurves.front().value.control_y = 128;
                    a.lines.front().value.half_width_bits = 0x41000000;
                    const std::array<VectorPoint, 2> diagonal_hints{{{257, 127}, {257, 129}}};
                    vector_edit_detail::cut_endpoint(a, layer, 0, false, diagonal_hints, wire, nodes, refs, storage,
                                                     work, {}, &editor);
                    const auto& edges = a.crosspoints.front().value.words;
                    check(edges[0] == 3 && edges[1] == 3 && edges[4] == (mac ? 263u : 264u) && edges[5] == 120 &&
                              edges[12] == (mac ? 263u : 264u) && edges[13] == 136,
                          "finite 45-degree cut anchors preserve platform cotangent rounding");
                }
            }
    }
}
void apply(VectorLineArchive& a, Layer& l, bool first, bool cache, std::uint32_t width = 0x40200000,
           std::stop_token stop = {}) {
    std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
    vector_edit_detail::partition_endpoint(a, l, 0, first, cache, width, wire, nodes, refs, storage, work, stop);
}
}  // namespace
void platform_vertex_fans() {
    for (int example : {0, 1, 2})
        for (auto platform : {StylosInputPlatform::Win32, StylosInputPlatform::MacI386}) {
            const bool collision = example == 1, variable = example == 2;
            auto g = fixture(true);
            const bool mac = platform == StylosInputPlatform::MacI386;
            const int j = collision ? 4096 : 1600;
            const int x1 = collision ? 4997 : j + 256, y1 = collision ? 3135 : j;
            const int x2 = collision ? 5012 : j, y2 = collision ? 3119 : j + 256;
            g.vertices = {{0, {j, j, {0, 1}}, {}}, {1, {x1, y1, {0}}, {}}, {2, {x2, y2, {1}}, {}}};
            g.subcurves = {{0, {0, 1, (j + x1) / 2, (j + y1) / 2, 0, {}}, {}},
                           {1, {0, 2, (j + x2) / 2, (j + y2) / 2, 1, {}}, {}}};
            g.models[1].value.line = 1;
            g.models[0].value.flags = g.models[1].value.flags = 3;
            g.lines = {{0, {{{0, 1}}, std::bit_cast<unsigned>(collision ? 32.f : 16.f), 0, {}}, {}},
                       {1, {{{1, 1}}, std::bit_cast<unsigned>(32.f), 0, {}}, {}}};
            g.high_water = {2, -1, 1, 1, -1, 1};
            if (variable) {
                g.lines[0].value.half_width_bits = std::bit_cast<unsigned>(13.f);
                g.models[0].value.flags = 1;
                g.scales = {{0, {0x3f9e2762u, 0}, {}}, {1, {0x3f9e2762u, 0x3f800000u}, {}}};
                g.subcurves[0].value.scales = {0, 1};
                g.high_water[1] = 1;
            }
            Layer layer;
            layer.family = 0x22100000;
            std::uint64_t wire = 1024, nodes = variable ? 11 : 9, refs = variable ? 22 : 20, storage = 0, work = 0;
            vector_graph_detail::Editor editor(g, layer, vector_graph_detail::OwnerLists{{0, 1, 2}, {0, 1}, {0, 1}},
                                               wire, nodes, refs, storage, work);
            editor.use_drawing_limits();
            editor.platform = platform;
            vector_edit_detail::repair_vertex_endpoints(g, layer, 0, 0, {{0, 0}, {1, 0}}, wire, nodes, refs, storage,
                                                        work, {}, &editor);
            layer.specific = encode_vector_line_archive(g);
            const auto saved = decode_vector_line_archive(layer);
            if (collision) {
                check(saved.crosspoints.size() == (mac ? 0u : 2u),
                      "native angular key collision controls CP allocation");
                continue;
            }
            if (variable) {
                check(saved.crosspoints.size() == 2 && saved.crosspoints[0].value.words[5] == (mac ? 1616u : 1615u),
                      "variable endpoint width rounds at the native multiply and radius bias");
                continue;
            }
            const std::array<unsigned, 14> first{0,    2,    0,    0,    mac ? 1599u : 1600u, 1615, 0, 0,
                                                 1583, 1583, 1591, 1583, mac ? 1600u : 1599u, 1584};
            const std::array<unsigned, 14> second{2,    0,    0, 0, 1568, mac ? 1599u : 1600u, 1568, 1598,
                                                  1583, 1583, 0, 0, 1631, mac ? 1600u : 1599u};
            check(saved.crosspoints.size() == 2 && saved.crosspoints[0].value.words == first &&
                      saved.crosspoints[1].value.words == second,
                  "unequal-width right-angle join preserves native anchor and control words");
        }
}
int main() {
    try {
        platform_vertex_fans();
        singular_crosspoint_words();
        {
            auto a = fixture(true);
            Layer l;
            for (int id = 5000; id > 0; --id)
                a.scales.push_back({id, {0x3f800000, 0}, {}});
            a.high_water[1] = 5000;
            std::uint64_t wire = 100000, nodes = 5008, refs = 20, storage{}, work{};
            vector_graph_detail::Editor e(
                a, l, vector_graph_detail::OwnerLists(std::vector<int>{}, std::vector<int>{}, std::vector<int>{}), wire,
                nodes, refs, storage, work);
            e.indexed_lookup = true;
            e.node_limit = vector_graph_detail::max_drawing_records;
            e.reference_limit = 600000;
            vector_edit_detail::partition_endpoint(a, l, 0, true, true, 0x40200000, wire, nodes, refs, storage, work,
                                                   {}, &e);
            check(nodes == 5009 && a.crosspoints.size() == 1 && a.crosspoints.front().value.words[0] == 1,
                  "a real endpoint cut adds a crosspoint to a large drawing using the active editor's limits");
        }
        for (bool first : {false, true})
            for (bool variable : {false, true}) {
                auto a = fixture(first, variable);
                const auto source = a;
                Layer l;
                apply(a, l, first, first);
                const std::uint32_t x = first ? 0 : 32, t = first ? 0 : 0x3f800000;
                const std::uint32_t y0 = first ? 2 : std::uint32_t(-3), y2 = first ? std::uint32_t(-3) : 2;
                check(
                    a.crosspoints.size() == 1 && a.crosspoints[0].index == 0 &&
                        a.crosspoints[0].value.words ==
                            std::array<std::uint32_t, 14>{1, 1, t, t, x, y0, 0, 0, x, 0, 0, 0, x, y2},
                    "straight fixed/variable cut matches independent literal CP words with floor at fractional radius");
                check(a.models[0].value.scalars == std::array<int, 8>{0, 0, 33, 1, -3, -3, 36, 4},
                      "mixed endpoint cache unions5A53F0's trunc(width)+1 instead of wholeMC inflate");
                check(a.high_water[4] == 0 && l.runtime_vector_high_water[4] == 0 &&
                          a.models[0].suffix == source.models[0].suffix &&
                          a.subcurves[0].suffix == source.subcurves[0].suffix,
                      "fresh CP uses reconstructed H while unrelated typed suffixes survive");
                check(a.scales.size() == source.scales.size() &&
                          a.subcurves[0].value.scales == source.subcurves[0].value.scales,
                      "variable cut consumes endpoint width without creating or interpolating Scale nodes");
            }
        {
            auto a = fixture(true);
            a.vertices.push_back({3, {-32, -64, {2}}, {}});
            a.vertices.push_back({4, {32, 64, {3}}, {}});
            a.vertices[0].value.subcurves = {0, 3, 2};
            a.subcurves.push_back({2, {0, 3, 0, 0, 1, {}}, {}});
            a.subcurves.push_back({3, {0, 4, 0, 0, 1, {}}, {}});
            a.models[1].value.subcurves = {1, 2, 3};
            a.high_water[0] = 4;
            a.high_water[2] = 3;
            Layer l;
            apply(a, l, true, true);
            check(a.crosspoints[0].value.words == std::array<std::uint32_t, 14>{1, 3, 0x3d200002, 0, 1, 2, 0, 0, 0, 0,
                                                                                0, 0, std::uint32_t(-2),
                                                                                std::uint32_t(-3)},
                  "three-ray asymmetric fan uses native F32 angles and both descriptor modes");
        }
        {
            auto a = fixture(true);
            a.models[0].value.crosspoints = {7, -1};
            VectorCrosspoint cp;
            cp.words.fill(0x12345678);
            cp.words[0] = cp.words[1] = 0;
            a.crosspoints = {{7, cp, {0xbc}}};
            a.high_water[4] = 99;
            Layer l;
            apply(a, l, true, true);
            check(a.crosspoints[0].suffix == Bytes{0xbc} && a.crosspoints[0].value.words[6] == 0x12345678 &&
                      a.crosspoints[0].value.words[10] == 0x12345678 && a.high_water[4] == 99 &&
                      !l.runtime_vector_high_water[4],
                  "reused CP preserves inactive controls/suffix and raw H/order without allocating");
        }
        for (bool alias : {false, true}) {
            auto a = fixture(true);
            for (auto& v : a.vertices)
                v.value.y = 128;
            a.vertices[1].value.x = 4;
            a.subcurves[0].value.control_x = -2;
            a.subcurves[0].value.control_y = 128;
            a.models[0].value.flags = 2;
            VectorCrosspoint cp;
            cp.words[0] = cp.words[1] = 1;
            cp.words[2] = cp.words[3] = 0x3dcccccd;
            cp.words[6] = cp.words[10] = 0x12345678;
            a.crosspoints = {{7, cp, {0xcd}}};
            a.models[0].value.crosspoints = {alias ? 7 : -1, 7};
            a.high_water[4] = 99;
            Layer l;
            apply(a, l, true, true, 0x40000000);
            const auto& out = a.crosspoints[0].value;
            check(
                out.words[0] == 1 && out.words[1] == 1 && out.words[2] == 0x3dcccccd && out.words[3] == 0x3dcccccd &&
                    out.words[4] == std::uint32_t(-1) && out.words[5] == 125 && out.words[12] == std::uint32_t(-1) &&
                    out.words[13] == 129,
                "quadratic dominant-axis first root plus companion clamp retains t.1 and native F32 complement/floor discriminator");
            check(alias ? (a.crosspoints.size() == 1 && out.words[6] == 0x12345678 && out.words[10] == 0x12345678)
                        : (a.crosspoints.size() == 2 && a.crosspoints[1].value.words[6] == 0x12345678),
                  "ordered same-MC CP alias preserves inactive words while fresh CP leaves companion untouched");
        }
        {
            auto a = fixture(true);
            const auto before = encode_vector_line_archive(a);
            Layer l;
            std::stop_source stop;
            stop.request_stop();
            bool cancelled{};
            try {
                apply(a, l, true, true, 0x40200000, stop.get_token());
            } catch (const std::exception&) {
                cancelled = true;
            }
            check(cancelled && encode_vector_line_archive(a) == before && !l.runtime_vector_high_water[4],
                  "pre-cancelled endpoint rewrite publishes no CP or allocator state");
        }
        const std::array<std::array<std::uint32_t, 14>, 3> first{
            {{2, 0, 0, 0, 256, 260, 255, 260, 254, 261, 0, 0, 255, 252},
             {3, 0, 0, 0, 248, 260, 0, 0, 0, 0, 0, 0, 255, 252},
             {4, 0, 0, 0, 256, 260, 0, 0, 232, 260, 0, 0, 255, 252}}};
        const std::array<std::array<std::uint32_t, 14>, 3> second{
            {{0, 2, 0, 0, 258, 248, 0, 0, 254, 261, 254, 262, 253, 263},
             {0, 3, 0, 0, 264, 255, 0, 0, 0, 0, 0, 0, 248, 260},
             {0, 4, 0, 0, 258, 263, 0, 0, 232, 260, 0, 0, 253, 248}}};
        for (int kind = 0; kind < 3; ++kind) {
            const std::array<std::array<int, 2>, 3> rays{{{-120, -44}, {0, -128}, {120, -44}}};
            auto a = fixture(true);
            a.vertices = {{0, {256, 256, {0, 1}}, {}},
                          {1, {384, 256, {0}}, {}},
                          {2, {256 + rays[kind][0], 256 + rays[kind][1], {1}}, {}}};
            a.subcurves[0].value = {0, 1, 272, 256, 0, {}};
            a.subcurves[1].value = {0, 2, 256, 256, 1, {}};
            a.models[0].value.flags = a.models[1].value.flags = 7;
            a.models[1].value.line = 1;
            a.lines[0].value.members = {{0, 1}};
            a.lines[0].value.half_width_bits = 0x40820000;
            auto b = a.lines[0];
            b.index = 1;
            b.value.members = {{1, 1}};
            b.value.half_width_bits = 0x41010000;
            a.lines.push_back(b);
            a.high_water[5] = 1;
            Layer l;
            std::uint64_t wire = 2000, nodes = 20, refs = 20, storage{}, work{};
            vector_edit_detail::rebuild_line_endpoints(a, l, 0, {{0, 0}, {1, 0}}, wire, nodes, refs, storage, work, {});
            check(a.crosspoints.size() == 2 && a.crosspoints[0].value.words == first[kind] &&
                      a.crosspoints[1].value.words == second[kind],
                  "general same-plane corner modes2/3/4 match independent unequal-width complete CP literals");
            check(a.models[0].value.crosspoints == std::array<int, 2>{0, -1} &&
                      a.models[1].value.crosspoints == std::array<int, 2>{1, -1} && a.models[0].value.flags == 7 &&
                      a.models[1].value.flags == 7 && l.runtime_vector_high_water[4] == 1,
                  "general corner allocates both neighbor slots without setting retained flags");
        }
        std::cout << checks << " vector endpoint profile checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
