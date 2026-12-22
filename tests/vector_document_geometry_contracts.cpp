#include "vector_document_geometry_fixture.hpp"
#include "retas/document_geometry.hpp"
#include "retas/fill.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/capacity.hpp"
#include "../src/document/vector_document_geometry.hpp"
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <new>
#include <unistd.h>
namespace {
using namespace retas;
using namespace retas_test;
int checks{};
long fail_after = -1, stop_after = -1, mutate_after = -1;
std::stop_source* stopping{};
Document* mutate{};
std::size_t decoder_suffix_size{};
bool decoded_oversized_suffix{};
void check(bool v, const char* t) {
    ++checks;
    if (!v)
        throw std::runtime_error(t);
}
template <class F> void rejects(F f, const char* t) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, t);
}
ImageResolutionRequest request(int w = 48, int h = 48, double dpi = 288) {
    return {{double(w), 0, dpi}, {double(h), 0, dpi}, dpi, w, h, true};
}
Document line(int depth = 32, std::uint32_t root = 0x22100000, std::uint32_t plane = 0x21210001, int x = 0, int y = 0) {
    return Document(decode_cel(vector_line_fixture(depth, root, plane, x, y)));
}
struct State {
    Bytes wire;
    bool modified, undo, redo;
    std::uint64_t generation, selection;
    RegionSelection selected;
};
State state(const Document& d) {
    return {encode_cel(d.data), d.modified(),         d.can_undo(),
            d.can_redo(),       d.state_generation(), d.region_selection_generation(),
            d.region_selection};
}
bool same(const State& a, const State& b) {
    return a.wire == b.wire && a.modified == b.modified && a.undo == b.undo && a.redo == b.redo &&
           a.generation == b.generation && a.selection == b.selection && a.selected == b.selected;
}
void saved(const Document& d) {
    const auto& owner = d.data.layers[0];
    auto expected = owner.specific;
    const auto live = owner.specific;
    if (owner.family == 0x21200000 || owner.family == 0x20800000) {
        auto wire = decode_vector_paint_archive(owner);
        for (auto& face : wire.faces)
            face.value.flags &= 0xffffu;
        for (auto& record : wire.gradations) {
            auto g = decode_vector_gradation(record.value);
            g.flags &= 0xffffu;
            for (auto& id : g.faces)
                if (id < 0)
                    id = -1;
            record.value = encode_vector_gradation(g);
        }
        for (auto& record : wire.textures) {
            auto t = decode_vector_texture(record.value);
            t.flags &= 0xffffu;
            for (auto& id : t.faces)
                if (id < 0)
                    id = -1;
            record.value = encode_vector_texture(t);
        }
        expected = encode_vector_paint_archive(wire);
    }
    const auto r = decode_cel(encode_cel(d.data));
    check(
        r.layers[0].specific == expected && owner.specific == live &&
            r.layers[0].planes[0].specific == owner.planes[0].specific,
        "CEL retains transformed topology and suffixes while canonicalizing Face/material flags and null material pointers without mutating live state");
    check(!r.layers[0].planes[0].raster && r.composite().same_pixels(d.data.composite()),
          "reopened native vectors regenerate pixels without raster replacement");
}
void suffixes(const VectorLineArchive& a, const VectorLineArchive& b) {
    check(a.header_suffix == b.header_suffix && a.body_suffix == b.body_suffix && a.layer_suffix == b.layer_suffix,
          "base wrapper suffixes survive geometry");
    const auto pool = [](const auto& x, const auto& y) {
        if (x.size() != y.size())
            return false;
        for (std::size_t i = 0; i < x.size(); ++i)
            if (x[i].index != y[i].index || x[i].suffix != y[i].suffix)
                return false;
        return true;
    };
    check(pool(a.vertices, b.vertices) && pool(a.scales, b.scales) && pool(a.subcurves, b.subcurves) &&
              pool(a.models, b.models) && pool(a.crosspoints, b.crosspoints) && pool(a.lines, b.lines),
          "all pool identities, order and suffixes survive");
}
}  // namespace
void* operator new(std::size_t n) {
    if (decoder_suffix_size && n == decoder_suffix_size)
        decoded_oversized_suffix = true;
    if (fail_after == 0) {
        fail_after = -1;
        throw std::bad_alloc();
    }
    if (fail_after > 0)
        --fail_after;
    if (stop_after == 0) {
        stop_after = -1;
        stopping->request_stop();
    } else if (stop_after > 0)
        --stop_after;
    if (mutate_after == 0) {
        mutate_after = -1;
        mutate->data.layers[0].common.opacity = 41;
    } else if (mutate_after > 0)
        --mutate_after;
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
        for (int depth : {32, 64})
            for (auto root : {0x22100000u, 0x24400000u, 0x20000200u})
                for (auto plane : {0x21110001u, 0x21120001u, 0x21210001u, 0x21220001u}) {
                    auto d = line(depth, root, plane, 3, -2);
                    const auto before = decode_vector_line_archive(d.data.layers[0]);
                    const auto bytes = d.data.layers[0].planes[0].specific;
                    auto out = d.change_image_resolution(request());
                    const auto& l = d.data.layers[0];
                    auto a = decode_vector_line_archive(l);
                    check(out.geometry_changed && out.metadata_changed && d.modified() && !d.can_undo() &&
                              !d.can_redo(),
                          "public native vector resolution clears geometry history");
                    check(a.vertices[0].value.x == 264 && a.vertices[0].value.y == 192 &&
                              a.vertices[1].value.x == 648 && a.vertices[1].value.y == 192,
                          "anisotropic resolution uses old DOCUMENT dimensions and old root point once");
                    check(a.lines[0].value.half_width_bits == 0x41c00000 &&
                              a.models[0].value.scalars == std::array<int, 8>{264, 192, 649, 193, 240, 168, 673, 217} &&
                              a.lines[0].value.archived_bounds == VectorBounds{240, 168, 673, 217},
                          "literal native bounds use SX-scaled F32 width and endpoint+1");
                    check(l.common.x == 0 && l.common.y == 0 && l.common.width == 48 && l.common.height == 48 &&
                              l.common.resolution == 288,
                          "new vector root dimensions/DPI reset point");
                    const auto& c = l.planes[0].common;
                    check(c.width == 768 && c.height == 768 && c.depth == 0 && c.resolution == 4608 &&
                              l.planes[0].specific == bytes,
                          "zero constructor extent becomes ratio16 Common without topology rewrite");
                    check(!d.data.has_unrendered_content() && d.data.composite_pixel(28, 12) == Pixel::rgba8(0, 0, 255),
                          "Vert-Line aliases render actual transformed Document pixels");
                    suffixes(a, before);
                    saved(d);
                }
        {
            auto d = line();
            const auto before = decode_vector_line_archive(d.data.layers[0]);
            const auto bytes = d.data.layers[0].planes[0].specific;
            auto& l = d.data.layers[0];
            l.common.x = 99;
            l.common.y = -11;
            l.planes[0].common.x = 7;
            l.planes[0].common.y = -3;
            d.trim_document(TrimPacket{{3, 2, 24, 18}, {0, 0}, 1});
            auto a = decode_vector_line_archive(d.data.layers[0]);
            check(a.vertices[0].value.x == 80 && a.vertices[0].value.y == 96 &&
                      a.models[0].value.scalars == std::array<int, 8>{80, 96, 337, 97, 64, 80, 353, 113} &&
                      a.lines[0].value.archived_bounds == VectorBounds{64, 80, 353, 113},
                  "Trim offsets all corners by global target TL times minus16, independently of old root XY");
            const auto& p = d.data.layers[0].planes[0];
            check(p.common.width == 384 && p.common.height == 288 && p.common.x == 7 && p.common.y == -3 &&
                      p.specific == bytes,
                  "crop uses global edges and preserves child point/depth/position");
            check(d.data.composite_pixel(10, 6) == Pixel::rgba8(0, 0, 255), "Trim reaches shifted native pixels");
            suffixes(a, before);
            saved(d);
            Document q(decode_cel(vector_line_fixture(32, 0x22100000, 0x21210001, 17, -21, 100, 100)));
            q.change_image_size({{64, 0, 144}, {64, 0, 144}, 9, {}});
            a = decode_vector_line_archive(q.data.layers[0]);
            check(a.vertices[0].value.x == -160 && a.vertices[0].value.y == -160 &&
                      q.data.layers[0].planes[0].common.width == 1024,
                  "ImageSize center dispatches vector pool crop");
        }
        for (double ratio : {1.5, 1.0 / 144}) {
            auto d = line();
            d.data.layers[0].planes[0].common.resolution = 144 * ratio;
            d.data.base.lengths[0] = {100, 0, 144};
            d.data.base.lengths[1] = {100, 0, 144};
            d.trim_document(TrimPacket{{1, 1, 65, 65}, {0, 0}, 1});
            const auto& c = d.data.layers[0].planes[0].common;
            check(c.width == (ratio == 1.5 ? 98 : 0) && c.height == (ratio == 1.5 ? 98 : 0),
                  "arbitrary ratio crop truncates edges separately and permits zero vector extent");
            auto q = line();
            q.data.layers[0].planes[0].common.resolution = 144 * ratio;
            q.change_image_resolution(request(65, 65));
            check(q.data.layers[0].planes[0].common.width == (ratio == 1.5 ? 97 : 0),
                  "arbitrary ratio Resolution truncates direct extent, including zero");
        }
        {
            auto d = line();
            d.data.layers[0].common.x = std::numeric_limits<int>::min();
            d.data.layers[0].common.y = std::numeric_limits<int>::max();
            d.trim_document(TrimPacket{{0, 0, 24, 18}, {0, 0}, 1});
            check(d.data.layers[0].common.x == 0 && d.data.layers[0].common.y == 0 &&
                      decode_vector_line_archive(d.data.layers[0]).vertices[0].value.x == 128,
                  "vector crop does not evaluate unused old-root coordinate subtraction");
        }
        {
            auto d = line();
            auto a = decode_vector_line_archive(d.data.layers[0]);
            a.vertices.push_back({2, {1431655765, 0, {}}, {}});
            a.vertices.push_back({3, {-1431655765, 0, {}}, {}});
            a.high_water[0] = 3;
            d.data.layers[0].specific = encode_vector_line_archive(a);
            d.data.base.lengths[0] = {2, 0, 144};
            d.change_image_resolution(request(3, 24));
            a = decode_vector_line_archive(d.data.layers[0]);
            check(a.vertices[2].value.x == std::numeric_limits<int>::max() &&
                      a.vertices[3].value.x == -std::numeric_limits<int>::max(),
                  "finite fractional values beyond raw INT_MAX are admitted when truncated native coordinates fit");
        }
        {
            auto d = line();
            auto a = decode_vector_line_archive(d.data.layers[0]);
            a.vertices[0].value.x = -1;
            a.vertices[0].value.y = 1;
            a.vertices[1].value.x = 1;
            a.vertices[1].value.y = -1;
            d.data.layers[0].specific = encode_vector_line_archive(a);
            d.data.layers[0].common.x = 3;
            d.data.layers[0].common.y = -2;
            d.change_image_resolution(request());
            a = decode_vector_line_archive(d.data.layers[0]);
            check(a.vertices[0].value.x == 70 && a.vertices[0].value.y == -62 && a.vertices[1].value.x == 73 &&
                      a.vertices[1].value.y == -66,
                  "MultiplyPoint truncates once after separately rounded translation");
        }
        for (auto kinds : {std::array{2u, 4u}, std::array{1u, 2u}, std::array{3u, 3u}}) {
            auto d = line();
            auto a = decode_vector_line_archive(d.data.layers[0]);
            a.vertices.push_back({2, {0, 0, {1}}, {}});
            a.vertices.push_back({3, {10, 0, {1}}, {}});
            a.subcurves.push_back({1, {2, 3, 999, 999, 1, {}}, {}});
            VectorModelCurve m;
            m.flags = 0x33;
            m.line = 1;
            m.targets = {-1, -1};
            m.crosspoints = {0, -1};
            m.subcurves = {1};
            a.models.push_back({1, m, {}});
            VectorLine l;
            l.members = {{1, 1}};
            l.half_width_bits = 0x40000000;
            a.lines.push_back({1, l, {}});
            VectorCrosspoint c;
            c.words[0] = kinds[0];
            c.words[1] = kinds[1];
            c.words[2] = 0x7fc01234;
            c.words[3] = 0x80000000;
            constexpr std::array<int, 10> points{-1, -1, -30, 7, 3, -20, 40, 8, 11, 1};
            for (std::size_t i = 0; i < 10; ++i)
                c.words[i + 4] = std::bit_cast<std::uint32_t>(points[i]);
            a.crosspoints.push_back({0, c, Bytes{0xcc}});
            a.high_water = {3, -1, 1, 1, 0, 1};
            d.data.layers[0].specific = encode_vector_line_archive(a);
            d.change_image_resolution(request(32, 24, 288));
            a = decode_vector_line_archive(d.data.layers[0]);
            auto expected = kinds[0] == 2   ? VectorBounds{-30, -20, 13, 8}
                            : kinds[0] == 1 ? VectorBounds{-2, -20, 41, 9}
                                            : VectorBounds{-2, -2, 13, 3};
            check(a.lines[1].value.archived_bounds == expected,
                  "all live orphan Lines recompute profiles with exact kind branches despite missing plane refs");
            check(a.crosspoints[0].value.words[2] == 0x7fc01234 && a.crosspoints[0].value.words[3] == 0x80000000,
                  "inactive profile F32 NaN/signedzero bits remain exact");
            saved(d);
        }
        {
            auto d = line();
            auto a = decode_vector_line_archive(d.data.layers[0]);
            VectorModelCurve m;
            m.flags = 3;
            m.line = 1;
            m.targets = {-1, -1};
            m.crosspoints = {-1, -1};
            m.scalars = {1, 2, 3, 4, 5, 6, 7, 8};
            a.models.push_back({1, m, {}});
            a.high_water[3] = 1;
            a.lines.push_back({1, {{{1, 1}}, 0, 0, {9, 10, 11, 12}}, {}});
            a.high_water[5] = 1;
            d.data.layers[0].specific = encode_vector_line_archive(a);
            d.change_image_resolution(request());
            a = decode_vector_line_archive(d.data.layers[0]);
            check(a.models[1].value.scalars == m.scalars &&
                      a.lines[1].value.archived_bounds == VectorBounds{5, 6, 7, 8},
                  "empty Model retains bounds while its parent Line resets and unions its stroke");
        }
        for (int depth : {32, 64})
            for (auto root : {0x21200000u, 0x20800000u}) {
                Document d(decode_cel(vector_paint_fixture(depth, root, 3, -2)));
                auto before = decode_vector_paint_archive(d.data.layers[0]);
                const auto bytes = d.data.layers[0].planes[0].specific;
                d.change_image_resolution(request());
                auto a = decode_vector_paint_archive(d.data.layers[0]);
                check(a.base.models[0].value.scalars == std::array<int, 8>{264, 192, 649, 705, 0, 0, 0, 0} &&
                          a.loops[0].value.archived_bounds == VectorBounds{264, 192, 649, 705} &&
                          a.regions[0].value.outer.archived_bounds == a.loops[0].value.archived_bounds,
                      "Paint/Select recompute both loop bounds and clear Model stroke without Line parent");
                check(a.border.common.width == 384 && a.border.common.height == 384 &&
                          a.border.common.resolution == 2304,
                      "Paint border ratio uses NEW root DPI and retains old border DPI");
                check(a.gradnodes[0].value == Bytes{0xde, 0xad} && a.faces[0].value.flags == 0x12340001 &&
                          a.border.topology_suffix == before.border.topology_suffix &&
                          a.core_suffix == before.core_suffix && d.data.layers[0].planes[0].specific == bytes,
                      "inactive GradNode, full flags and all retained suffixes survive");
                check(!d.data.has_unrendered_content() && d.data.composite_pixel(28, 20) == Pixel::rgba8(255, 0, 0),
                      "postgeometry ratio16 Common reaches actual Paint rendering");
                saved(d);
                Document q(decode_cel(vector_paint_fixture(depth, root, 99, -77)));
                q.trim_document(TrimPacket{{3, 2, 24, 18}, {0, 0}, 1});
                a = decode_vector_paint_archive(q.data.layers[0]);
                check(a.loops[0].value.archived_bounds == VectorBounds{80, 96, 337, 353} &&
                          a.regions[0].value.outer.archived_bounds == a.loops[0].value.archived_bounds &&
                          a.border.common.width == 384 && a.border.common.height == 288,
                      "Paint Crop offsets loops and resizes global border carrier");
                saved(q);
            }
        for (int kind = 0; kind < 5; ++kind) {
            auto d = line();
            auto& l = d.data.layers[0];
            auto& p = l.planes[0];
            if (kind < 2) {
                Writer top, lines, s;
                vector_refs(top, kind ? std::initializer_list<int>{0, 1} : std::initializer_list<int>{0, 0});
                vector_refs(top, kind ? std::initializer_list<int>{4096} : std::initializer_list<int>{0});
                vector_refs(lines, {0});
                s.section(top.data);
                s.section(lines.data);
                p.specific = s.data;
            }
            if (kind == 2) {
                l.planes.push_back(p);
                l.planes.back().common.flags[1] = 0;
            }
            if (kind == 3)
                l.family = 0x40004000;
            if (kind == 4) {
                auto a = decode_vector_line_archive(l);
                a.vertices[0].value.x = std::numeric_limits<int>::max();
                l.specific = encode_vector_line_archive(a);
            }
            const auto before = state(d);
            rejects([&] { d.change_image_resolution(request()); },
                    "invalid topology/extension/overflow rejects whole candidate");
            check(same(state(d), before), "invalid geometry preserves bytes/page/history/selection/dirty/generation");
        }
        for (int depth : {32, 64})
            for (int kind : {1, 2, 4})
                for (auto root : {0x21200000u, 0x20800000u}) {
                    const auto leaf = kind == 4 ? vector_texture_leaf(depth) : vector_gradient_leaf(kind == 2);
                    Document d(decode_cel(
                        vector_paint_fixture(depth, root, 3, -2, kind == 4 ? 4 : 2, leaf, vector_material_nodes())));
                    const auto before = decode_vector_paint_archive(d.data.layers[0]);
                    check(!d.data.has_unrendered_content(),
                          "independent native active material fixture is renderable before geometry");
                    d.change_image_resolution(request());
                    auto a = decode_vector_paint_archive(d.data.layers[0]);
                    if (kind == 4) {
                        const auto old = decode_vector_texture(before.textures[0].value),
                                   t = decode_vector_texture(a.textures[0].value);
                        check(t.origin_x == 264 && t.origin_y == 192 && t.scale_x_bits == 0x41c00000 &&
                                  t.scale_y_bits == 0x42000000 && t.rotation_bits == 0 && t.shear_x_bits == 0,
                              "public Texture resolution persists literal origin/basis decomposition");
                        check(
                            t.offscreen == old.offscreen && t.metadata == old.metadata && t.faces == old.faces &&
                                t.flags == old.flags && t.suffix == old.suffix,
                            "public Texture transform preserves exact framed source image, metadata, duplicate/null refs and suffix");
                    } else {
                        const auto old = decode_vector_gradation(before.gradations[0].value),
                                   g = decode_vector_gradation(a.gradations[0].value);
                        check(g.start_x == 72 && g.start_y == -64,
                              "public material origin includes rounded root translation");
                        if (kind == 1)
                            check(g.end_x == 79 && g.end_y == -59 && g.minor_ratio_bits == 0x7fc12345,
                                  "public linear material uses normal projection and retains unused NaN scalar bits");
                        else
                            check(g.end_x != old.end_x || g.end_y != old.end_y,
                                  "public radial material executes whole36-sample reconstruction");
                        check(
                            g.stops == old.stops && g.faces == old.faces && g.flags == old.flags &&
                                g.suffix == old.suffix && a.gradnodes[0].value == before.gradnodes[0].value,
                            "public gradient transform preserves ordered nodes, colors, nullable duplicate face refs and all raw metadata");
                    }
                    check(!d.data.has_unrendered_content() && d.data.composite_pixel(28, 20) == Pixel::rgba8(0, 0, 255),
                          "transformed actual active gradient/texture renders opaque blue through Document");
                    saved(d);
                }
        for (int kind = 0; kind < 5; ++kind) {
            Document d(decode_cel(
                vector_paint_fixture(32, 0x21200000, 0, 0, 2, vector_gradient_leaf(), vector_material_nodes())));
            auto a = decode_vector_paint_archive(d.data.layers[0]);
            auto g = decode_vector_gradation(a.gradations[0].value);
            if (kind == 0)
                g.stops = {0, 0};
            if (kind == 1)
                g.stops = {0, 99};
            if (kind == 2)
                g.faces = {};
            if (kind == 3)
                g.faces = {99};
            if (kind == 4) {
                auto second = g;
                second.faces = {};
                a.gradations.push_back({1, encode_vector_gradation(second), {}});
                a.face_high_water[4] = 1;
            }
            a.gradations[0].value = encode_vector_gradation(g);
            d.data.layers[0].specific = encode_vector_paint_archive(a);
            const auto before = state(d);
            rejects([&] { d.change_image_resolution(request()); },
                    "all material reference graphs reject dead/shared stop or missing/mismatched reverse face");
            check(same(state(d), before), "material graph rejection preserves all source state atomically");
        }
        {
            Document d(decode_cel(
                vector_paint_fixture(32, 0x21200000, 0, 0, 2, vector_gradient_leaf(), vector_material_nodes())));
            auto a = decode_vector_paint_archive(d.data.layers[0]);
            auto node = decode_vector_gradnode(a.gradnodes[0].value);
            node.position_bits = 0x7fc01111;
            a.gradnodes[0].value = encode_vector_gradnode(node);
            const auto nodes = a.gradnodes;
            d.data.layers[0].specific = encode_vector_paint_archive(a);
            auto& l = d.data.layers[0];
            Plane sibling = l.planes[0];
            Writer source, other;
            vector_refs(source, {0});
            vector_refs(source, {});
            vector_refs(source, {});
            vector_refs(other, {});
            vector_refs(other, {0});
            vector_refs(other, {});
            l.planes[0].specific = source.data;
            sibling.specific = other.data;
            l.planes.push_back(sibling);
            check(d.data.has_unrendered_content(),
                  "fixture has renderer-only invalid stop/same-plane material restrictions");
            d.change_image_resolution(request());
            a = decode_vector_paint_archive(d.data.layers[0]);
            check(
                a.gradnodes[0].value == nodes[0].value && a.gradnodes[1].value == nodes[1].value &&
                    decode_vector_gradation(a.gradations[0].value).end_x == 7,
                "geometry ignores stop number values and same-plane sampling restrictions while preserving known graph");
        }
        {
            auto d = line();
            auto a = decode_vector_line_archive(d.data.layers[0]);
            a.models[0].value.flags = 0;
            a.models[0].value.scalars = {};
            a.subcurves[0].value.control_x = 64;
            a.subcurves[0].value.control_y = 192;
            a.subcurves[0].value.scales = {0, 1};
            a.high_water[1] = 1;
            a.scales = {{0, {0x3f800000, 0}, {0xab}}, {1, {0x40000000, 0x3f800000}, {0xac}}};
            VectorModelCurve orphan;
            orphan.line = -1;
            orphan.targets = {-1, -1};
            orphan.crosspoints = {-1, -1};
            orphan.scalars = {11, 12, 13, 14, 15, 16, 17, 18};
            a.models.push_back({1, orphan, {}});
            a.high_water[3] = 1;
            VectorCrosspoint c;
            c.words[0] = 3;
            c.words[1] = 3;
            c.words[2] = 0x7fc01111;
            c.words[3] = 0x80000000;
            for (int i = 0; i < 5; ++i) {
                c.words[4 + 2 * i] = std::bit_cast<std::uint32_t>(2 * i + 1);
                c.words[5 + 2 * i] = std::bit_cast<std::uint32_t>(-2 * i - 1);
            }
            a.crosspoints.push_back({0, c, {0xaf}});
            a.high_water[4] = 0;
            d.data.layers[0].specific = encode_vector_line_archive(a);
            d.change_image_resolution(request());
            a = decode_vector_line_archive(d.data.layers[0]);
            check(a.models[0].value.scalars == std::array<int, 8>{96, 256, 577, 385, 48, 208, 625, 433},
                  "quadratic variable-width bounds union controls and use maximum raw scale times new halfwidth");
            check(a.models[1].value.scalars == orphan.scalars, "unvisited orphan Model cached bounds stay unchanged");
            constexpr std::array<int, 10> points{1, -2, 4, -6, 7, -10, 10, -14, 13, -18};
            for (std::size_t i = 0; i < 10; ++i)
                check(std::bit_cast<int>(a.crosspoints[0].value.words[i + 4]) == points[i],
                      "all five orphan profile point pairs undergo matrix truncation");
            check(a.scales[1].value.scale_bits == 0x40000000 && a.scales[1].value.parameter_bits == 0x3f800000,
                  "width-node raw bits and parameters are not rescaled");
        }
        {
            Document d(decode_cel(vector_paint_fixture()));
            auto a = decode_vector_paint_archive(d.data.layers[0]);
            Writer gradient;
            gradient.u32(0xf00d0001);
            vector_refs(gradient, {});
            vector_refs(gradient, {});
            for (int v : {1, -1, 7, -7})
                gradient.i32(v);
            gradient.u32(0x7fc01234);
            gradient.u8(0xdb);
            a.gradations.push_back({0, gradient.data, {0xdc}});
            a.face_high_water[4] = 0;
            Writer texture;
            texture.section(Bytes{0xde, 0xad});
            texture.string(Bytes{0x81, 0x40, 0});
            texture.u32(0xaabb0001);
            vector_refs(texture, {});
            texture.i32(9);
            texture.i32(-9);
            for (auto v : {0x7fc01111u, 0x80000000u, 0x7f800000u, 0x3f800000u})
                texture.u32(v);
            texture.u8(0xdd);
            a.textures.push_back({0, texture.data, {0xdf}});
            a.face_high_water[5] = 0;
            d.data.layers[0].specific = encode_vector_paint_archive(a);
            const auto before = state(d);
            rejects([&] { d.change_image_resolution(request()); },
                    "Resolution rejects nonfinite scalar in an unused live Texture");
            check(same(state(d), before), "invalid inactive material Resolution rolls back atomically");
            d.trim_document(TrimPacket{{3, 2, 24, 18}, {0, 0}, 1});
            a = decode_vector_paint_archive(d.data.layers[0]);
            auto g = decode_vector_gradation(a.gradations[0].value);
            auto t = decode_vector_texture(a.textures[0].value);
            check(g.start_x == -47 && g.start_y == -33 && g.end_x == -41 && g.end_y == -39 && g.flags == 0xf00d0001 &&
                      g.minor_ratio_bits == 0x7fc01234 && g.suffix == Bytes{0xdb, 0xdc},
                  "Crop translates every inactive Gradation endpoint and retains inactive scalar bits/suffix");
            check(t.origin_x == -39 && t.origin_y == -41 && t.offscreen == Bytes{0, 0, 0, 2, 0xde, 0xad} &&
                      t.scale_x_bits == 0x7fc01111 && t.rotation_bits == 0x7f800000 &&
                      t.metadata == Bytes{0x81, 0x40, 0},
                  "Crop changes every Texture origin while preserving embedded bytes, metadata and transform bits");
            Plane companion;
            companion.family = 0x21210001;
            companion.common = d.data.layers[0].planes[0].common;
            Writer top, lines, s;
            vector_refs(top, {0});
            vector_refs(top, {});
            vector_refs(lines, {});
            s.section(top.data);
            s.section(lines.data);
            companion.specific = s.data;
            d.data.layers[0].planes.push_back(companion);
            const auto invalid = state(d);
            rejects([&] { d.trim_document(TrimPacket{{0, 0, 10, 10}, {0, 0}, 1}); },
                    "Border and Vert-Line cannot share intrusive vertex ownership");
            check(same(state(d), invalid) && d.data.has_unrendered_content(),
                  "cross-Border ownership conflict also prevents partial paint rendering");
        }
        {
            auto d = line();
            Writer top, lines, s;
            vector_refs(top, {});
            vector_refs(top, {});
            vector_refs(lines, {0});
            s.section(top.data);
            s.section(lines.data);
            d.data.layers[0].planes[0].specific = s.data;
            check(!d.data.has_unrendered_content(), "topology lists need not equal endpoint/Line member sets");
            d.change_image_resolution(request());
            check(decode_vector_line_archive(d.data.layers[0]).vertices[0].value.x == 192,
                  "independent valid topology remains transformable");
        }
        {
            auto d = line();
            auto a = decode_vector_line_archive(d.data.layers[0]);
            a.lines[0].value.half_width_bits = 0x7f7fffff;
            d.data.layers[0].specific = encode_vector_line_archive(a);
            auto before = state(d);
            rejects([&] { d.change_image_resolution(request()); },
                    "finite F32 maximum half-width expansion rejects before narrowing");
            check(same(state(d), before), "half-width narrowing rejection leaves all live geometry unchanged");
        }
        {
            auto d = line();
            for (auto color : {0xffff00000000ffffull, 0xffff0000ffff0000ull})
                d.transact("prior vector color",
                           [&](auto& data) { set_vector_plane_line_color(data.layers[0], 0, color); });
            d.undo();
            d.set_region_selection(rectangle_selection({2, 3, 4, 5}));
            check(d.can_undo() && d.can_redo(), "fixture owns real vector undo and redo states");
            d.change_image_resolution(request());
            auto cleared = cleared_selection({}, {48, 48});
            cleared.carrier_dpi = 288;
            check(!d.can_undo() && !d.can_redo() && d.region_selection == cleared,
                  "accepted vector geometry clears history and replaces selection carrier at actual DPI");
        }
        {
            auto d = line();
            auto& bytes = d.data.layers[0].specific;
            const auto old_size = bytes.size();
            bytes.resize(33U * 1024U * 1024U, 0xee);
            decoder_suffix_size = bytes.size() - old_size + 1;
            decoded_oversized_suffix = false;
            // The staging limit is cumulative. Keep one byte less than the
            // charge for this owner available after preceding owners.
            const auto& layer = d.data.layers.front();
            std::uint64_t size = bytes.size();
            for (const auto& plane : layer.planes)
                size += plane.specific.size();
            std::uint64_t used = capacity::bytes - 16 * size + 1, work{};
            rejects([&] { vector_geometry_detail::validate(layer, used, work, {}); },
                    "aggregate vector staging overflow accepted");
            check(!decoded_oversized_suffix && d.data.base.width() == 32 && !d.modified(),
                  "staging rejection occurs before typed decoder allocates the large suffix");
            used = capacity::bytes - 16 * size;
            vector_geometry_detail::validate(layer, used, work, {});
            decoder_suffix_size = 0;
            check(used == capacity::bytes && work == 2 * size && decoded_oversized_suffix,
                  "exact remaining staging capacity should admit the owner");
            d.change_image_resolution(request());
            check(d.data.base.width() == 48 && d.modified(), "representable large vector owner failed resolution");
        }
        for (bool material : {false, true}) {
            const auto fixture = [&] {
                return material ? Document(decode_cel(vector_paint_fixture(
                                      32, 0x21200000, 0, 0, 2, vector_gradient_leaf(), vector_material_nodes())))
                                : line();
            };
            int failures{};
            bool complete{};
            for (long n = 0; n < 2000; ++n) {
                auto d = fixture();
                auto before = state(d);
                try {
                    fail_after = n;
                    d.change_image_resolution(request());
                    fail_after = -1;
                } catch (const std::bad_alloc&) {
                    fail_after = -1;
                    ++failures;
                    check(same(state(d), before), "real vector allocation failure rolls back all state");
                    continue;
                } catch (...) {
                    fail_after = -1;
                    throw;
                }
                complete = true;
                break;
            }
            check(complete && failures > 30, "allocation sweep reaches bounds/encoding/final publisher");
            int cancelled{};
            for (long n = 0; n < 2000; ++n) {
                auto d = fixture();
                auto before = state(d);
                std::stop_source stop;
                stopping = &stop;
                stop_after = n;
                bool failed{};
                try {
                    d.change_image_resolution(request(), true, stop.get_token());
                } catch (const std::exception&) {
                    failed = true;
                }
                stop_after = -1;
                stopping = nullptr;
                if (stop.stop_requested()) {
                    ++cancelled;
                    check(failed && same(state(d), before), "late cancellation rolls back all vector state");
                } else {
                    check(!failed && cancelled > 30, "stop sweep reaches uncancelled publication");
                    break;
                }
            }
            auto d = fixture();
            const auto bytes = d.data.layers[0].specific;
            mutate = &d;
            mutate_after = 50;
            rejects([&] { d.change_image_resolution(request()); }, "reentrant metadata mutation invalidates candidate");
            mutate_after = -1;
            mutate = nullptr;
            check(d.data.base.width() == 32 && d.data.layers[0].specific == bytes &&
                      d.data.layers[0].common.opacity == 41 && !d.modified(),
                  "stale operation retains foreign metadata without geometry publication");
        }
        {
            auto d = line();
            auto before = state(d);
            check(!d.change_image_resolution(request(), false).geometry_changed && same(state(d), before),
                  "declined vector geometry has no publication");
            const auto dir = std::filesystem::temp_directory_path() /
                             std::filesystem::path("vector-geometry-" + std::to_string(getpid()));
            std::filesystem::create_directory(dir);
            d.change_image_resolution(request());
            d.save(dir / "paint.dga");
            auto r = decode_cel(read_file(dir / "paint.dga"));
            check(!d.modified() && d.can_save_exact() && r.dga && !r.has_unrendered_content() &&
                      r.composite().same_pixels(d.data.composite()),
                  "production save adopts transformed native baseline and reopens DGA pixels");
            std::filesystem::remove_all(dir);
        }
        std::cout << checks << " vector document geometry contract checks passed\n";
    } catch (const std::exception& e) {
        fail_after = stop_after = mutate_after = -1;
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
