#include "../src/vector/render/vector_stored_line.hpp"
#include "../src/document/selection/selection_vector_render.hpp"
#include "retas/vector_render.hpp"
#include <iostream>

using namespace retas;
using namespace retas::vector_render_detail;
namespace {
int checks{};
void check(bool v, const char* text) {
    ++checks;
    if (!v)
        throw std::runtime_error(text);
}
StoredLinePlane thin(std::uint64_t color) {
    StoredLinePlane p;
    VectorLineSpan s;
    s.start = s.control = {160, 160};
    s.end = {320, 160};
    s.linear = s.fixed_width = true;
    s.half_width = 4;
    s.model_index = 0;
    p.lines.strokes.push_back({0, color, {s}});
    p.line_bounds.push_back({144, 144, 337, 177});
    p.model_bounds[0] = p.line_bounds[0];
    return p;
}
}  // namespace
int main() {
    try {
        {
            auto plane = thin(0xffff00000000ffffull);
            for (int i = 1; i < 19; ++i) {
                auto stroke = plane.lines.strokes.front();
                stroke.line_index = i;
                plane.lines.strokes.push_back(std::move(stroke));
                plane.line_bounds.push_back(plane.line_bounds.front());
            }
            VectorRenderContext ctx{1506, 1130, 32, 144, 16, {}, std::nullopt, 2};
            auto image = render_stored_line_output({&plane, 1}, ctx, StoredLineOutputSampling::AA2);
            check(image.pixel(15, 10).a > 0 && image.pixel(1505, 1129).a == 0,
                  "nineteen short stored lines share a single page resolve");
        }
        {
            VectorRenderContext ctx{96, 64, 32, 144, 16, {}, std::nullopt, 2};
            auto red = thin(0xffff00000000ffffull);
            red.color = 0xffff00000000ffffull;
            auto blue = thin(0xffffffff00000000ull);
            blue.color = 0xffffffff00000000ull;
            const std::array painted{red, blue};
            const std::array with_empty{StoredLinePlane{}, red, StoredLinePlane{}, blue};
            const auto expected = render_stored_line_cache_planes(painted, ctx);
            check(expected.pixel(15, 10).a > 0 &&
                      std::max(expected.pixel(15, 10).r, expected.pixel(15, 10).b) > expected.pixel(15, 10).g &&
                      render_stored_line_cache_planes(with_empty, ctx).same_pixels(expected),
                  "empty trace planes leave the two colored plane cache unchanged");
            const auto active_cost = stored_line_cache_costs(painted, ctx);
            const auto padded_cost = stored_line_cache_costs(with_empty, ctx);
            check(padded_cost.work == active_cost.work, "empty trace planes add no mask rasterization work");
        }
        {
            const StoredLinePlane empty;
            VectorRenderContext ctx{1506, 1130, 32, 144, 16, {}, std::nullopt, 4};
            ctx.clipboard_affine = true;
            const auto output = render_clipboard_lines({&empty, 1}, ctx, {});
            check(output.pixels.tiles.empty() && output.resolved_blocks.empty() && output.touched_blocks.empty(),
                  "empty affine modal4 line planes leave every block untouched");
        }
        for (int depth : {32, 64}) {
            auto p = thin(0xffff00000000ffffull);
            VectorRenderContext ctx{64, 32, depth, 144, 16, {}, std::nullopt, 1};
            check(can_render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x),
                  "private native fractional4 owner surface admits actual shared geometry");
            const auto mean = render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x);
            const auto expected = depth == 32 ? Pixel::rgba8(255, 0, 0, 127) : Pixel{65535, 0, 0, 32767};
            check(mean.pixel(15, 10) == expected,
                  "native fractional4 thin body resolves two colored rows and two transparent rows by weighted mean");
            const auto direct = render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Plain1x);
            check(direct.pixel(15, 10) == Pixel::rgba8(255, 0, 0),
                  "plain1 owner surface preserves native inclusive integer body");
            ctx.oversample = 4;
            check(render_vector_line_geometry(p.lines, ctx).pixel(15, 10) == Pixel::rgba8(255, 0, 0),
                  "public legacy4 context retains its modal behavior independently of native output");
            ctx.clip = VectorBounds{15, 10, 16, 11};
            const auto cropped = render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x);
            check(cropped.pixel(15, 10) == expected && !cropped.pixel(16, 10).a,
                  "fractional4 clip preserves full physical block routing and restricts publication");
            ctx.clip.reset();
            p.line_bounds[0] = {99999, 99999, 100000, 100000};
            check(!render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x).pixel(15, 10).a,
                  "native output preserves original saved LC gate before emitting geometry");
        }
        {
            auto p = thin(0x00ff00000000ffffull);
            VectorRenderContext ctx{64, 32, 64, 144, 16, {}, std::nullopt, 1};
            check(!render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x).pixel(15, 10).a,
                  "fractional4/64 zero high-byte alpha weight suppresses low-byte-alpha samples");
        }
        {
            auto p = thin(0x010100000000ffffull);
            auto other = thin(0xffff0000ffff0000ull);
            auto& s = other.lines.strokes[0].spans[0];
            s.model_index = 1;
            s.start.y = s.control.y = s.end.y = 256;
            s.half_width = 16;
            other.lines.strokes[0].line_index = 1;
            p.lines.strokes.push_back(other.lines.strokes[0]);
            p.line_bounds.push_back({144, 240, 337, 273});
            p.model_bounds[1] = p.line_bounds.back();
            VectorRenderContext ctx{64, 32, 32, 144, 16, {}, std::nullopt, 1};
            const auto source = render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x);
            check(source.pixel(15, 16) == Pixel::rgba8(0, 255, 0) && !source.tiles.empty(),
                  "fractional4 source contains an opaque sample in the same physical tile");
            check(source.pixel(15, 10) == Pixel{},
                  "mean32 alpha rounded to zero preserves transparent white even inside a nonempty tile");
        }
        {
            auto p = thin(0x800000000000ffffull);
            auto q = thin(0x8000ffff00000000ull);
            const std::array planes{p, q};
            VectorRenderContext ctx{64, 32, 64, 144, 16, {}, std::nullopt, 1};
            check(!render_stored_line_output(planes, ctx, StoredLineOutputSampling::Fractional4x).pixel(15, 10).a,
                  "fractional4 retains full64 per-plane compose low-byte truncation before weighted resolve");
        }
        {
            auto p = thin(0xffff00000000ffffull);
            VectorRenderContext ctx{64, 32, 32, 144, 16, {}, std::nullopt, 1};
            p.reserved_storage = std::uint64_t(PTRDIFF_MAX);
            check(!can_render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x),
                  "native4 admission jointly bills output source, scratch, companion, marks and dirty-index storage");
            std::stop_source stop;
            stop.request_stop();
            bool denied = false;
            try {
                (void)render_stored_line_output({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x, stop.get_token());
            } catch (const std::runtime_error&) {
                denied = true;
            }
            check(denied, "native output cancellation refuses before partial publication");
        }
        {
            const auto p = thin(0xffff00000000ffffull);
            VectorRenderContext ctx{64, 32, 32, 144, 16, {}, std::nullopt, 1};
            const auto cost = stored_line_output_costs({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x);
            bool denied = false;
            try {
                (void)stored_line_output_costs({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x,
                                               {std::uint64_t(PTRDIFF_MAX) - cost.storage + 1, 0});
            } catch (const std::length_error&) {
                denied = true;
            }
            check(denied, "native output admission counts prior retained owners before generating new polygons");
            denied = false;
            try {
                (void)stored_line_output_costs({&p, 1}, ctx, StoredLineOutputSampling::Fractional4x,
                                               {0, UINT64_MAX - cost.work + 1});
            } catch (const std::length_error&) {
                denied = true;
            }
            check(denied, "native output admission counts cumulative preparation and render work");
        }
        std::cout << checks << " stored Line output sampling checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
