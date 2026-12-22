#include "../src/vector/render/vector_stored_render_costs.hpp"
#include "retas/vector_face_render.hpp"
#include <array>
#include <bit>
#include <cstdlib>
#include <iostream>
#include <new>

namespace {
using namespace retas;
using namespace retas::vector_render_detail;
int checks{};
bool forbid_large_copy{}, attempted_large_copy{};
void check(bool value, const char* reason) {
    ++checks;
    if (!value)
        throw std::runtime_error(reason);
}
template <class F> bool rejects(F operation) {
    try {
        operation();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}
StoredLinePlane line() {
    StoredLinePlane p;
    VectorLineSpan span;
    span.start = span.control = {160, 160};
    span.end = {320, 160};
    span.linear = span.fixed_width = true;
    span.half_width = 4;
    span.model_index = 7;
    p.lines.strokes.push_back({3, 0xffff00000000ffffull, {span}});
    p.line_bounds = {{144, 144, 337, 177}};
    p.model_bounds[7] = p.line_bounds.front();
    return p;
}
VectorRenderContext context(int depth = 32, unsigned aa = 2) {
    return {64, 32, depth, 144, 16, {}, std::nullopt, aa};
}
VectorFaceGeometry face() {
    VectorFaceGeometry g;
    g.vertices = {{16, 16}, {80, 16}, {80, 80}, {16, 80}};
    g.color = 0xffff0000ffff0000ull;
    VectorFaceModel model;
    model.inside_loop = 0;
    model.spans = {{0, 1, 0, 0}, {1, 2, 0, 0}, {2, 3, 0, 0}, {3, 0, 0, 0}};
    g.models = {model};
    g.loops = {{{{0, 1}}}};
    return g;
}
}  // namespace
void* operator new(std::size_t size) {
    if (forbid_large_copy && size > 128U * 1024U) {
        attempted_large_copy = true;
        throw std::bad_alloc();
    }
    if (auto* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void* operator new[](std::size_t size) {
    return ::operator new(size);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
int main() {
    try {
        constexpr std::uint64_t storage_limit = PTRDIFF_MAX, work_limit = UINT64_MAX;
        for (int depth : {32, 64})
            for (unsigned aa : {1u, 2u}) {
                const auto p = line();
                const auto c = context(depth, aa);
                const auto base = stored_line_planes_costs({&p, 1}, c);
                check(
                    can_render_stored_line_planes({&p, 1}, c) && base.storage > 0 && base.work > 0,
                    "costs use the real normal stored RGBA1x/AA2 admission without forcing an8bit cache or output sampling mode");
                const auto aggregate = stored_line_planes_costs({&p, 1}, c, {1234, 4321});
                check(aggregate.storage == base.storage + 1234 && aggregate.work == base.work + 4321,
                      "preceding storage and work remain additive in normal stored admission");
                auto reserved = p;
                reserved.reserved_storage = 17;
                reserved.reserved_work = 29;
                const auto projection = stored_line_planes_costs({&reserved, 1}, c);
                check(projection.storage == base.storage + 17 && projection.work == base.work + 29,
                      "source projection reserved storage/work are preserved separately from preceding resources");
                check(p.lines.strokes.front().spans.front().start == VectorPoint{160, 160} &&
                          p.model_bounds.at(7) == VectorBounds{144, 144, 337, 177},
                      "normal admission does not modify held geometry or saved model gates");
                check(
                    rejects([&] { (void)stored_line_planes_costs({&p, 1}, c, {storage_limit - base.storage + 1, 0}); }),
                    "normal renderer storage is checked cumulatively with previously retained owners");
                check(rejects([&] { (void)stored_line_planes_costs({&p, 1}, c, {0, work_limit - base.work + 1}); }),
                      "normal renderer preparation and execution work remain cumulatively bounded");
            }
        {
            const auto c = context();
            const auto empty = stored_line_planes_costs({}, c);
            const auto aggregate = stored_line_planes_costs({}, c, {1234, 4321});
            check(aggregate.storage == empty.storage + 1234 && aggregate.work == empty.work + 4321,
                  "empty source batches retain the existing budget instead of dropping the first-view storage carrier");
            check(rejects([&] { (void)stored_line_planes_costs({}, c, {storage_limit - empty.storage + 1, 0}); }),
                  "empty source normal admission still enforces aggregate retained storage limits");
        }
        {
            const auto c = context();
            auto p = line();
            auto& span = p.lines.strokes.front().spans.front();
            span.start.x = span.control.x = 134217500;
            span.end.x = 134217660;
            check(
                !can_render_stored_line_planes({&p, 1}, c) &&
                    rejects([&] { (void)stored_line_planes_costs({&p, 1}, c); }),
                "renderer fixed-point admission rejects raw134217500 even though a looser tool geometry domain can retain it");
        }
        {
            const auto c = context();
            auto p = line();
            p.line_bounds.clear();
            check(rejects([&] { (void)stored_line_planes_costs({&p, 1}, c); }),
                  "normal renderer LC gate count validation is shared by the cost interface");
            p = line();
            p.model_bounds.clear();
            check(rejects([&] { (void)stored_line_planes_costs({&p, 1}, c); }),
                  "normal renderer missing saved MC gate is rejected before candidate publication");
        }
        {
            const auto p = line();
            for (int mode = 0; mode < 3; ++mode) {
                auto c = context();
                if (mode == 0)
                    c.oversample = 4;
                if (mode == 1)
                    c.depth = 1;
                if (mode == 2)
                    c.base_scale = 4;
                check(rejects([&] { (void)stored_line_planes_costs({&p, 1}, c); }),
                      "normal costs preserve the normal admission profile independently of bit/output adapters");
            }
        }
        {
            const auto p = line();
            const auto c = context();
            std::stop_source stop;
            stop.request_stop();
            check(rejects([&] { (void)stored_line_planes_costs({&p, 1}, c, {}, stop.get_token()); }) &&
                      p.lines.strokes.front().spans.front().start == VectorPoint{160, 160},
                  "caller cancellation propagates through normal admission without modifying the held source");
        }
        {
            const std::array sources{line(), line()};
            const auto c = context();
            const auto single = stored_line_planes_costs({sources.data(), 1}, c);
            const auto both = stored_line_planes_costs(sources, c);
            check(both.storage > single.storage && both.work > single.work,
                  "all stored source siblings participate in normal resource admission");
        }
        {
            StoredPaintPlane p;
            p.lines = line();
            auto c = context();
            c.width = 8192;
            c.height = 4096;
            check(can_render_stored_line_planes({&p.lines, 1}, c) && can_render_stored_paint_planes({&p, 1}, c),
                  "ordinary AA2 and Paint both admit a sparse stroke on a large owner");
            const auto costs = stored_paint_planes_costs({&p, 1}, c);
            check(costs.storage > 0 && costs.work > 0 && costs.work < work_limit,
                  "full Paint costs retain sparse actual Line execution rather than charging a dense frame resolve");
            const auto aggregate = stored_paint_planes_costs({&p, 1}, c, {1234, 4321});
            check(aggregate.storage == costs.storage + 1234 && aggregate.work == costs.work + 4321,
                  "full Paint cumulative resources are additive through its real sparse preparation and executor");
            check(
                rejects([&] { (void)stored_paint_planes_costs({&p, 1}, c, {storage_limit - costs.storage + 1, 0}); }) &&
                    rejects([&] { (void)stored_paint_planes_costs({&p, 1}, c, {0, work_limit - costs.work + 1}); }),
                "full Paint enforces aggregate resources including real execution blocks");
        }
        for (int depth : {32, 64}) {
            const auto g = face();
            const auto c = context(depth);
            StoredPaintPlane lines, faces;
            lines.lines = line();
            faces.faces = {&g};
            const std::array source{lines, faces};
            const auto line_cost = stored_paint_planes_costs({&lines, 1}, c);
            const auto costs = stored_paint_planes_costs(source, c);
            check(can_render_stored_paint_planes(source, c) && costs.storage > line_cost.storage &&
                      costs.work > line_cost.work,
                  "real solid Face programs and the Line/Face block union participate in full Paint admission");
            auto hidden = source;
            hidden[1].visible = false;
            const auto hidden_cost = stored_paint_planes_costs(hidden, c);
            check(hidden_cost.storage == costs.storage && hidden_cost.work == costs.work,
                  "hidden Paint sibling Faces remain in full-source resource admission");
            check(g == face() && source[0].lines.model_bounds.at(7) == VectorBounds{144, 144, 337, 177},
                  "full Paint cost planning preserves borrowed Face topology and original LC/MC gates");
            check(rejects([&] { (void)stored_paint_planes_costs(source, c, {0, work_limit - costs.work + 1}); }),
                  "full Paint returned work includes the final union-block scratch/resolve allowance");
            auto mixed = lines;
            mixed.faces = {&g};
            check(rejects([&] { (void)stored_paint_planes_costs({&mixed, 1}, c); }),
                  "full Paint costs preserve actual separate Line/Face plane ownership admission");
        }
        {
            const auto c = context();
            const auto base = stored_paint_planes_costs({}, c);
            const auto aggregate = stored_paint_planes_costs({}, c, {1234, 4321});
            check(aggregate.storage == base.storage + 1234 && aggregate.work == base.work + 4321,
                  "empty full Paint batches retain the joint mask/source ledger and previous resources");
            check(rejects([&] { (void)stored_paint_planes_costs({}, c, {storage_limit - base.storage + 1, 0}); }),
                  "empty full Paint cumulative storage remains bounded");
        }
        {
            const auto g = face();
            StoredPaintPlane p;
            p.faces = {&g};
            auto c = context();
            c.oversample = 1;
            const auto plain = stored_paint_planes_costs({&p, 1}, c),
                       seeded = stored_paint_planes_costs({&p, 1}, c, {1234, 4321});
            check(plain.storage > 0 && plain.work > 0 && seeded.storage == plain.storage + 1234 &&
                      seeded.work == plain.work + 4321,
                  "normal1 BYTE Paint costs retain source admission and additive preceding resources");
            c.depth = 64;
            check(rejects([&] { (void)stored_paint_planes_costs({&p, 1}, c); }),
                  "normal1 WORD Paint remains outside actual renderer admission");
            c = context();
            std::stop_source stop;
            stop.request_stop();
            check(rejects([&] { (void)stored_paint_planes_costs({&p, 1}, c, {}, stop.get_token()); }) && g == face(),
                  "full Paint pre-cancellation preserves the borrowed Face source without any output publication");
            p.faces = {nullptr};
            check(rejects([&] { (void)stored_paint_planes_costs({&p, 1}, c); }),
                  "full Paint cost admission rejects a missing real Face source");
        }
        for (int depth : {32, 64}) {
            const auto g = face();
            const std::array<const VectorFaceGeometry*, 1> refs{&g};
            const VectorFacePlaneView view{refs};
            const auto c = context(depth);
            const auto base = stored_face_planes_costs({&view, 1}, c),
                       aggregate = stored_face_planes_costs({&view, 1}, c, {1234, 4321});
            check(can_render_vector_face_planes({&view, 1}, c) && base.storage > 0 && base.work > 0,
                  "Face-only costs use the same complete owner preparation as actual normal AA2 render admission");
            check(aggregate.storage == base.storage + 1234 && aggregate.work == base.work + 4321,
                  "Face-only previous source/derived storage and work remain cumulative");
            check(rejects(
                      [&] { (void)stored_face_planes_costs({&view, 1}, c, {storage_limit - base.storage + 1, 0}); }) &&
                      rejects([&] { (void)stored_face_planes_costs({&view, 1}, c, {0, work_limit - base.work + 1}); }),
                  "Face-only returned costs include its whole owner and block executor allowance in aggregate limits");
            const std::array all_siblings{view, view};
            const auto all = stored_face_planes_costs(all_siblings, c);
            check(all.storage > base.storage && all.work > base.work,
                  "Face-only caller-supplied sibling views all participate before any visibility filtering");
            check(g == face(), "Face-only borrowed geometry remains unchanged by synchronous cost preparation");
        }
        {
            const auto c = context();
            const auto base = stored_face_planes_costs({}, c),
                       aggregate = stored_face_planes_costs({}, c, {1234, 4321});
            check(aggregate.storage == base.storage + 1234 && aggregate.work == base.work + 4321,
                  "empty Face-only owners retain logical tile/mask/scratch costs and previous ledger resources");
            check(rejects([&] { (void)stored_face_planes_costs({}, c, {storage_limit - base.storage + 1, 0}); }),
                  "empty Face-only cumulative storage remains checked");
            check(stored_face_planes_costs({}, c, {0, 128ull << 20}).work >= 128ull << 20,
                  "empty Face-only owner preserves prior work");
        }
        {
            auto g = face();
            g.vertices = {{-1000000000, -1000000000},
                          {1000000000, -1000000000},
                          {1000000000, 1000000000},
                          {-1000000000, 1000000000}};
            const std::array<const VectorFaceGeometry*, 1> refs{&g};
            const VectorFacePlaneView view{refs};
            const auto c = context();
            check(can_render_vector_face_planes({&view, 1}, c) && stored_face_planes_costs({&view, 1}, c).work > 0,
                  "actual Face-only no-routed-point fallback admits a large raw bbox surrounding a small owner");
        }
        {
            auto g = face();
            g.material_flags = 2;
            auto gradient = std::make_shared<VectorGradationMaterial>();
            gradient->flags = 2;
            gradient->end_x = 1;
            gradient->minor_ratio_bits = std::bit_cast<std::uint32_t>(1.0e-36f);
            gradient->stops = {{0xffff000000000000ull, 0}, {0xffff00000000ffffull, 0x3f800000}};
            g.gradation = gradient;
            const std::array<const VectorFaceGeometry*, 1> refs{&g};
            const VectorFacePlaneView view{refs};
            auto c = context();
            c.width = 32;
            c.height = 24;
            StoredPaintPlane mixed;
            mixed.faces = {&g};
            // Face-only certifies rawY384 at the owner boundary:384/1e-36
            // exceeds F32 maximum. The actual mixed Paint runs stay near rawY80.
            check(
                stored_paint_planes_costs({&mixed, 1}, c).work > 0 && !can_render_vector_face_planes({&view, 1}, c) &&
                    rejects([&] { (void)stored_face_planes_costs({&view, 1}, c); }),
                "Face-only whole-owner gradient query domain rejects the small-graph case accepted by the distinct mixed Paint profile");
            gradient->minor_ratio_bits = 0x3f000000;
            check(can_render_vector_face_planes({&view, 1}, c) && stored_face_planes_costs({&view, 1}, c).work > 0,
                  "finite Face-only elliptic material remains admitted through its actual owner sampler");
        }
        {
            auto g = face();
            g.material_flags = 4;
            auto texture = std::make_shared<VectorTextureMaterial>();
            texture->flags = 1;
            texture->scale_x_bits = texture->scale_y_bits = 0x41800000;
            texture->image = Raster(2, 2, 32, 72);
            texture->image.set_pixel(0, 0, Pixel::rgba8(255, 0, 0));
            g.texture = texture;
            const std::array<const VectorFaceGeometry*, 1> refs{&g};
            const VectorFacePlaneView view{refs};
            const auto c = context();
            const auto before = *texture;
            const auto base = stored_face_planes_costs({&view, 1}, c);
            check(
                base.storage >= 2 * vector_texture_storage(*texture) && *texture == before,
                "Face-only costs retain real source/deep snapshot texture storage while preserving borrowed image bytes");
            attempted_large_copy = false;
            forbid_large_copy = true;
            bool denied{};
            try {
                (void)stored_face_planes_costs({&view, 1}, c, {storage_limit - base.storage + 1, 0});
            } catch (const std::length_error&) {
                denied = true;
            } catch (...) {
                forbid_large_copy = false;
                throw;
            }
            forbid_large_copy = false;
            check(denied && !attempted_large_copy && *texture == before,
                  "Face-only joint budget rejection precedes the actual large texture snapshot allocation");
            auto bad = std::make_shared<VectorTextureMaterial>(*texture);
            bad->scale_x_bits = 0;
            g.texture = bad;
            check(!can_render_vector_face_planes({&view, 1}, c) &&
                      rejects([&] { (void)stored_face_planes_costs({&view, 1}, c); }),
                  "Face-only cost entry uses complete real texture scalar/image admission");
        }
        {
            const auto g = face();
            const std::array<const VectorFaceGeometry*, 1> refs{&g};
            const VectorFacePlaneView view{refs};
            auto c = context();
            c.oversample = 1;
            check(rejects([&] { (void)stored_face_planes_costs({&view, 1}, c); }),
                  "Face-only cost entry preserves the actual AA2 owner context");
            c = context();
            std::stop_source stop;
            stop.request_stop();
            check(rejects([&] { (void)stored_face_planes_costs({&view, 1}, c, {}, stop.get_token()); }) && g == face(),
                  "Face-only cancellation preserves borrowed graphs and publishes no output");
        }
        std::cout << checks << " normal stored Line/Paint/Face cost checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "after " << checks << " checks: " << error.what() << '\n';
        return 1;
    }
}
