#include "vector_load_expectations.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/vector_color_metadata.hpp"
#include "../src/vector/render/vector_stored_line.hpp"
#include <iostream>

using namespace retas;
using namespace retas_test;
using namespace retas::vector_render_detail;
namespace {
int checks{};
void check(bool v, const char* m) {
    ++checks;
    if (!v)
        throw std::runtime_error(m);
}
VectorRenderContext context(int depth = 32, unsigned aa = 2) {
    return {64, 32, depth, 144, 16, {}, std::nullopt, aa};
}
StoredLinePlane overlap(bool zero = false) {
    StoredLinePlane p;
    for (int i = 0; i < 2; ++i) {
        VectorLineSpan s;
        s.start = s.control = {128, 256};
        s.end = {768, 256};
        s.linear = s.fixed_width = true;
        s.half_width = 48;
        s.model_index = i;
        p.lines.strokes.push_back(
            {i, i ? (zero ? 0x0000ffff00000000ull : 0x8000ffff00000000ull) : 0x800000000000ffffull, {s}});
        p.model_bounds[i] = {64, 192, 833, 321};
        p.line_bounds.push_back(p.model_bounds[i]);
    }
    return p;
}
}  // namespace
int main() {
    try {
        {
            auto d = decode_cel(vector_stored_line_fixture());
            auto& owner = d.layers[0];
            auto graph = decode_vector_line_archive(owner);
            auto& start = graph.vertices.front().value;
            const int x = start.x, y = start.y;
            start.subcurves.push_back(1);
            graph.vertices.push_back({2, {x, y, {1}}, {}});
            graph.subcurves.push_back({1, {2, 0, x + 1, y, 0, {}}, {}});
            auto& model = graph.models[0].value;
            model.subcurves.insert(model.subcurves.begin(), 1);
            model.flags = 0x12;
            model.crosspoints[1] = -1;
            graph.high_water[0] = 2;
            graph.high_water[2] = 1;
            Writer top, refs, wire;
            vector_refs(top, {0, 1, 2});
            vector_refs(top, {0});
            vector_refs(refs, {0});
            wire.section(top.data);
            wire.section(refs.data);
            owner.planes[0].specific = wire.data;
            owner.specific = encode_vector_line_archive(graph);
            const auto projected = decode_stored_line_planes(owner);
            const auto& line = projected.front().lines.strokes.front();
            check(line.spans.size() == 1 && line.spans.front().subcurve_index == 0 && !line.spans.front().round_start &&
                      line.spans.front().round_end && projected.front().line_profiles.empty(),
                  "collapsed first span consumes its own start profile and cap without emitting geometry");
            const auto pixels = render_stored_line_planes(projected, context());
            check(pixels.pixel(15, 8).a > 0 && pixels.pixel(6, 8).a == 0 &&
                      decode_vector_line_archive(owner).subcurves.size() == 2,
                  "surviving span draws without the skipped predecessor's endpoint decoration");
            // A repeated pointer and distinct coordinate-equal pointers take the
            // same terminal branch. Keep an empty material command in both cases.
            model.subcurves = {1};
            graph.subcurves.erase(graph.subcurves.begin());
            graph.vertices.front().value.subcurves = {1};
            graph.vertices[1].value.subcurves.clear();
            for (bool same_vertex : {false, true}) {
                if (same_vertex) {
                    graph.subcurves[0].value.vertex_a = 0;
                    graph.vertices[2].value.subcurves.clear();
                }
                owner.specific = encode_vector_line_archive(graph);
                const auto collapsed = decode_stored_line_planes(owner);
                check(collapsed.front().lines.strokes.front().spans.empty() &&
                          render_stored_line_planes(collapsed, context()).tiles.empty(),
                      "a coincident-only line retains its list slot without painting");
            }
        }

        {
            auto d = decode_cel(vector_stored_line_fixture(32, 2, true, true, true));
            auto& owner = d.layers[0];
            auto graph = decode_vector_line_archive(owner);
            auto& model = graph.models[0].value;
            // The final stored slot has no width samples. It owns the endpoint
            // profile, but emits no pixels and does not reopen the preceding loop.
            model.subcurves.push_back(4);
            graph.subcurves.push_back({4, {0, 0, INT_MAX, INT_MIN, 0, {}}, {}});
            graph.high_water[2] = 4;
            graph.vertices[0].value.subcurves.push_back(4);
            owner.specific = encode_vector_line_archive(graph);
            const auto data = owner.specific;
            auto projected = decode_stored_line_planes(owner);
            const auto& plane = projected.at(0);
            check(plane.lines.strokes.at(0).spans.size() == 4 && plane.line_profiles.size() == 4 &&
                      plane.line_profiles.front().start && !plane.line_profiles.back().end &&
                      !plane.lines.strokes.at(0).spans.back().round_end && owner.specific == data,
                  "empty trailing span preserves preceding closure and owns its cap");
            check(render_stored_line_planes(projected, context()).pixel(16, 8).a > 0,
                  "nonempty neighbour of a collapsed tail still draws");
            graph.subcurves.back().value.vertex_a = graph.subcurves.back().value.vertex_b = 1;
            graph.vertices[0].value.subcurves.pop_back();
            graph.vertices[1].value.subcurves.push_back(4);
            owner.specific = encode_vector_line_archive(graph);
            bool failed = false;
            try {
                (void)decode_stored_line_planes(owner);
            } catch (const std::invalid_argument&) {
                failed = true;
            }
            check(failed, "a detached self-loop cannot skip the chain continuity check");
        }
        for (int depth : {32, 64})
            for (bool missing : {false, true}) {
                auto d = decode_cel(vector_stored_line_fixture(depth));
                auto a = decode_vector_line_archive(d.layers[0]);
                if (missing)
                    a.vertices[0].value.subcurves.clear();
                else {
                    a.vertices.push_back({2, {500, 500, {0}}, {}});
                    a.high_water[0] = 2;
                }
                d.layers[0].specific = encode_vector_line_archive(a);
                d.layers[0].planes[0].common.flags[1] = 0;
                const auto raw = d.layers[0].specific;
                check(d.has_unrendered_content(),
                      "stored ordinary owner rejects missing or unrelated reciprocal adjacency globally");
                check(encode_cel(decode_cel(encode_cel(d))) == retas_test::load_expectation::from_document(d),
                      "attachment admission leaves unsupported saved graph byte-identical");
            }
        for (int depth : {32, 64})
            for (unsigned aa : {1u, 2u})
                for (bool zero : {false, true}) {
                    auto p = overlap(zero);
                    const auto ctx = context(depth, aa);
                    const auto expected =
                        zero ? (aa == 2 ? Pixel{}
                                        : (depth == 32 ? Pixel::rgba8(255, 0, 0, 128) : Pixel{65535, 0, 0, 32768}))
                             : (aa == 1 ? (depth == 32 ? Pixel::rgba8(83, 0, 170, 191) : Pixel{83, 0, 170, 255})
                                        : (depth == 32 ? Pixel::rgba8(0, 0, 255, 128) : Pixel{0, 0, 65535, 32768}));
                    check(can_render_stored_line_planes({&p, 1}, ctx),
                          "ordinary cached LC order and opacity discriminator admits");
                    check(render_stored_line_planes({&p, 1}, ctx).pixel(16, 16) == expected &&
                              stored_line_planes_pixel({&p, 1}, ctx, 16, 16) == expected,
                          "stored Line uses reversed1x or shared forward2x scratch, including zero-alpha overwrite");
                }
        for (int depth : {32, 64}) {
            auto a = overlap();
            auto b = a;
            a.lines.strokes.resize(1);
            a.line_bounds.resize(1);
            a.model_bounds.erase(1);
            b.lines.strokes.erase(b.lines.strokes.begin());
            b.line_bounds.erase(b.line_bounds.begin());
            b.model_bounds.erase(0);
            const std::array planes{a, b};
            check(render_stored_line_planes(planes, context(depth)).pixel(16, 16) ==
                      (depth == 32 ? Pixel::rgba8(83, 0, 170, 191) : Pixel{}),
                  "ordinary per-plane flush preserves low-byte64 alpha and weighted resolve boundary");
        }
        for (int depth : {32, 64})
            for (unsigned kind : {0u, 1u, 2u, 3u, 4u})
                for (bool variable : {false, true})
                    for (bool closed : {false, true}) {
                        const auto bytes = vector_stored_line_fixture(depth, kind, variable, closed, true);
                        auto d = decode_cel(bytes);
                        const auto raw = d.layers[0].specific;
                        const auto g = decode_stored_line_planes(d.layers[0]);
                        check(g[0].line_profiles.size() == g[0].lines.strokes[0].spans.size(),
                              "ordinary shared source owns exact saved forward profile order");
                        for (unsigned aa : {1u, 2u}) {
                            const auto ctx = context(depth, aa);
                            check(can_render_stored_line_planes(g, ctx),
                                  "stored ordinary fixed/variable quadratic descriptors admit");
                            const auto image = render_stored_line_planes(g, ctx);
                            if (kind == 2 || kind == 4)
                                check(image.pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                                      "ordinary stored descriptor extends actual pixels beyond body caps");
                            check(stored_line_planes_pixel(g, ctx, 5, 8) == image.pixel(5, 8),
                                  "ordinary stored query retains original block, gates and profile offset");
                        }
                        check(!d.has_unrendered_content() && d.layers[0].specific == raw,
                              "temporary native document uses stored ordinary frontend without raw mutation");
                        const auto reopened = decode_cel(encode_cel(d));
                        check(encode_cel(reopened) == retas_test::load_expectation::from_document(d) &&
                                  reopened.composite(depth).same_pixels(d.composite(depth)),
                              "temporary saved-profile native reopen restores actual document pixels");
                    }
        for (std::uint32_t family : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
            auto d = decode_cel(vector_stored_line_fixture(32, 2, false, false, false, 0x20000200, family));
            check(!d.has_unrendered_content() && d.composite_pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                  "temporary ordinary/pure/Vert aliases reach stored production rendering");
            bool rejected = false;
            try {
                (void)decode_vector_line_geometry(d.layers[0], 0);
            } catch (const std::invalid_argument&) {
                rejected = true;
            }
            check(rejected, "public Fresh/default decoder still refuses the same saved endpoint profile");
        }
        for (std::uint32_t family : {0x22100000u, 0x24400000u}) {
            auto d = decode_cel(vector_stored_line_fixture(32, 2, false, false, false, family));
            check(!d.has_unrendered_content() && d.composite_pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                  "formal output rerenders saved LC profiles independently of the normal mask cache");
        }
        for (int depth : {32, 64})
            for (bool closed : {false, true}) {
                auto d = decode_cel(vector_stored_line_fixture(depth, 2, false, closed, true));
                const auto baseline = d.composite(depth);
                auto a = decode_vector_line_archive(d.layers[0]);
                a.models[0].value.flags |= 0xde01000c;
                d.layers[0].specific = encode_vector_line_archive(a);
                const auto raw = d.layers[0].specific;
                check(
                    !d.has_unrendered_content() && d.composite(depth).same_pixels(baseline) &&
                        d.layers[0].specific == raw,
                    "stored ordinary renderer consumes only native low two flags and preserves side/marked/unknown bits for open and closed CP chains");
            }
        {
            auto d = decode_cel(vector_stored_line_fixture());
            auto a = decode_vector_line_archive(d.layers[0]);
            a.layer_suffix.resize(30U * 1024U * 1024U);
            d.layers[0].specific = encode_vector_line_archive(a);
            d.base.lengths[0].value = 4096;
            d.base.lengths[1].value = 1024;
            d.layers[0].common.width = 4096;
            d.layers[0].common.height = 1024;
            auto c = context();
            c.width = 4096;
            c.height = 1024;
            const auto g = decode_stored_line_planes(d.layers[0]);
            check(can_render_stored_line_planes(g, c),
                  "large retained source shares the32bit output storage admission");
            c.depth = 64;
            check(can_render_stored_line_planes(g, c), "retained source is also valid for a WORD output");
            check(!d.has_unrendered_content() && d.composite_pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                  "byte document query retains the expected source color");
            check(d.composite(64).pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                  "WORD output retains the expected source color");
        }
        for (bool model : {false, true})
            for (bool far : {false, true}) {
                auto d = decode_cel(vector_stored_line_fixture());
                auto a = decode_vector_line_archive(d.layers[0]);
                const VectorBounds gate =
                    far ? VectorBounds{99999, 99999, 100000, 100000} : VectorBounds{200, 128, 200, 145};
                if (model) {
                    auto& s = a.models[0].value.scalars;
                    s[4] = gate.left;
                    s[5] = gate.top;
                    s[6] = gate.right;
                    s[7] = gate.bottom;
                } else
                    a.lines[0].value.archived_bounds = gate;
                d.layers[0].specific = encode_vector_line_archive(a);
                check(!d.has_unrendered_content() &&
                          d.composite_pixel(16, 8) == (far ? Pixel{} : Pixel::rgba8(0, 0, 255)),
                      "ordinary original four-comparison LC/MC admits collapsed in-block gate and suppresses far gate");
            }
        {
            auto d = decode_cel(vector_stored_line_fixture());
            auto a = decode_vector_line_archive(d.layers[0]);
            a.crosspoints[0].value.words[0] = 99;
            d.layers[0].specific = encode_vector_line_archive(a);
            d.layers[0].planes[0].common.flags[1] = 0;
            check(d.has_unrendered_content(), "hidden invalid ordinary descriptor remains in complete owner admission");
        }
        {
            auto d = decode_cel(vector_stored_line_fixture());
            auto g = decode_stored_line_planes(d.layers[0]);
            g[0].line_bounds.clear();
            check(!can_render_stored_line_planes(g, context()),
                  "ordinary cached gate count mismatch refuses before indexing");
            g = decode_stored_line_planes(d.layers[0]);
            g[0].reserved_storage = std::uint64_t(PTRDIFF_MAX);
            check(!can_render_stored_line_planes(g, context()),
                  "ordinary stored source and sidecars share scratch storage budget");
            std::stop_source stop;
            stop.request_stop();
            bool failed = false;
            try {
                (void)render_stored_line_planes(g, context(), stop.get_token());
            } catch (const std::runtime_error&) {
                failed = true;
            }
            check(failed, "ordinary stored cancellation prevents partial publication");
        }
        {
            auto d = decode_cel(vector_stored_line_fixture());
            Document doc(d);
            doc.transact("Stored Line color",
                         [](auto& data) { set_vector_plane_line_color(data.layers[0], 0, 0xffff0000ffff0000ull); });
            check(doc.data.composite_pixel(5, 8) == Pixel::rgba8(0, 255, 0),
                  "native stored-profile color transaction recomputes production pixels");
            doc.undo();
            check(doc.data.composite_pixel(5, 8) == Pixel::rgba8(0, 0, 255),
                  "native stored-profile Undo restores original descriptor pixels");
            doc.redo();
            check(doc.data.composite_pixel(5, 8) == Pixel::rgba8(0, 255, 0),
                  "native stored-profile Redo restores committed color");
        }
        std::cout << checks << " stored ordinary Line behavior checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
