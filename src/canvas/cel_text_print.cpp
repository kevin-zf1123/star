#include "retas/capacity.hpp"
#include "retas/cel_text_print.hpp"
#include "retas/text_font_backend.hpp"
#include "retas/text_tool.hpp"
#include "../platform/text_font_backend_internal.hpp"
#include "../document/modal_document_guard.hpp"
#include "../vector/render/vector_line_output.hpp"
#include "paint_owner_render.hpp"
#include "../document/selection/selection_vector_render.hpp"
#include "cel_print_image_internal.hpp"
#include <algorithm>
#include <bit>
#include <cmath>

namespace retas {
namespace {
bool line_owner(std::uint32_t family) {
    return family == 0x22100000u || family == 0x24400000u || family == 0x20000200u;
}
bool paint_owner(std::uint32_t family) {
    return family == 0x21200000u || family == 0x20800000u;
}
bool general_depth(int value) {
    return value == 1 || value == 2 || value == 8 || value == 16 || value == 24 || value == 32 || value == 64;
}
std::vector<cel_print_detail::FrameSegment> prepare_frames(const DocumentData& data,
                                                           cel_print_detail::FrameColors colors,
                                                           resolution_detail::Budget& budget,
                                                           std::span<const std::uint8_t> retained) {
    std::uint64_t count{};
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        const auto& owner = data.layers[i];
        budget.poll();
        if (owner.family != 0x40001000u)
            continue;
        budget.visit(1);
        for (const auto& p : owner.planes) {
            budget.poll();
            budget.visit(1);
            if (p.specific.size() < 24)
                throw FormatError(0, "Truncated CEL print Frame parameters");
            if ((retained.empty() || retained[i]) && owner.common.flags[1] && p.common.flags[1])
                count += 50;
        }
    }
    if (!count)
        return {};
    budget.allocate(count * sizeof(cel_print_detail::FrameSegment) + sizeof(FramePrintGeometry));
    budget.visit(count);
    std::vector<cel_print_detail::FrameSegment> result;
    result.reserve(std::size_t(count));
    for (std::size_t l = 0; l < data.layers.size(); ++l) {
        const auto& owner = data.layers[l];
        budget.poll();
        if (owner.family != 0x40001000u || !owner.common.flags[1] || (!retained.empty() && !retained[l]))
            continue;
        for (std::size_t p = 0; p < owner.planes.size(); ++p) {
            budget.poll();
            const auto& plane = owner.planes[p];
            if (!plane.common.flags[1])
                continue;
            const auto geometry = frame_print_geometry(data, {l, p});
            const auto value = plane.family == 0x40001008u ? colors.standard : colors.camera;
            const auto opaque = Pixel::rgba8((value >> 8) & 255, (value >> 24) & 255, (value >> 40) & 255),
                       faint = Pixel::rgba8(opaque.r / 257, opaque.g / 257, opaque.b / 257, 64);
            for (int i = 0; i < 4; ++i)
                result.push_back({geometry.outline[i], geometry.outline[(i + 1) % 4], opaque, false});
            for (int i = 0; i < 40; ++i)
                result.push_back({geometry.safe_area[i], geometry.safe_area[(i + 1) % 40], faint, true});
            for (const auto& mark : geometry.marks)
                result.push_back({mark[0], mark[1], faint, true});
        }
    }
    return result;
}
int general_scale(double source, double target) {
    for (int value : {1, 2, 4, 8})
        if (source == numeric_detail::binary64(target * value))
            return value;
    return 0;
}
enum class GeneralPrintMode { Color, Inactive, Alpha };
void paint_general_alpha(Raster& target, const Layer& owner, const Raster& source, resolution_detail::Budget& budget) {
    using namespace vector_render_detail::output_terminal;
    if (source.depth == 2 || source.depth == 16)
        return;  // 63DF20's depth switch defaults.
    const auto d = density(owner.common.opacity, 32);
    const auto stride = source.tile_bytes() / 256;
    const std::size_t step = source.depth == 64 ? 8 : 4, alpha_offset = source.depth == 64 ? 6 : 3;
    for (const auto& [tile, bytes] : source.tiles) {
        budget.poll();
        const auto left = std::max<std::int64_t>(std::int64_t(tile.x) * 256, -std::int64_t(owner.common.x));
        const auto top = std::max<std::int64_t>(std::int64_t(tile.y) * 256, -std::int64_t(owner.common.y));
        const auto right = std::min(
            {std::int64_t(tile.x + 1) * 256, std::int64_t(source.width), std::int64_t(target.width) - owner.common.x});
        const auto bottom = std::min({std::int64_t(tile.y + 1) * 256, std::int64_t(source.height),
                                      std::int64_t(target.height) - owner.common.y});
        // 448720 calls each owner per target block. RCBlockGetter also clips
        // to source blocks. Each intersection resets the actual-format cursor;
        // 64D940 then advances four bytes even for source1/8/24.
        for (auto y0 = top; y0 < bottom;) {
            const auto y1 = std::min(bottom, ((y0 + owner.common.y) / 256 + 1) * 256 - owner.common.y);
            for (auto x0 = left; x0 < right;) {
                const auto x1 = std::min(right, ((x0 + owner.common.x) / 256 + 1) * 256 - owner.common.x);
                const auto cursor = std::size_t(y0 % 256) * stride +
                                    (source.depth == 1 ? std::size_t(x0 % 256) / 8
                                                       : std::size_t(x0 % 256) * unsigned(source.depth / 8));
                const auto last = cursor + std::size_t(y1 - y0 - 1) * stride + std::size_t(x1 - x0 - 1) * step +
                                  alpha_offset + (source.depth == 64 ? 1 : 0);
                // The native leaves read source before testing density/destA.
                // Certify that read even when the pixel result is invariant.
                if (last >= bytes->size())
                    throw std::invalid_argument("CEL print LAYP alpha read exceeds physical source tile");
                budget.visit(std::uint64_t(x1 - x0) * std::uint64_t(y1 - y0));
                for (auto y = y0; y < y1; ++y) {
                    budget.poll();
                    for (auto x = x0; x < x1; ++x) {
                        const auto at =
                            cursor + std::size_t(y - y0) * stride + std::size_t(x - x0) * step + alpha_offset;
                        const auto alpha = source.depth == 64
                                               ? unsigned((*bytes)[at]) | (unsigned((*bytes)[at + 1]) << 8)
                                               : unsigned((*bytes)[at]);
                        const auto gray = source.depth == 64 ? unsigned((std::uint64_t(alpha) * (257 * d + 1)) >> 24)
                                                             : alpha * (d + 1) >> 8;
                        const int dx = int(x + owner.common.x), dy = int(y + owner.common.y);
                        const auto old = target.pixel(dx, dy);
                        const auto out = behind_white(old, Pixel::rgba8(gray, gray, gray), 32);
                        if (out != old)
                            target.set_pixel(dx, dy, out);
                    }
                }
                x0 = x1;
            }
            y0 = y1;
        }
    }
    budget.poll();
}
void paint_general(Raster& target, const Layer& owner, resolution_detail::Budget& budget,
                   const adjust_render_detail::Tables* tables = nullptr,
                   GeneralPrintMode mode = GeneralPrintMode::Color) {
    using namespace vector_render_detail::output_terminal;
    if (!std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 || owner.common.opacity < 0 ||
        owner.common.opacity > 100)
        throw std::invalid_argument("Unsupported CEL print General owner");
    if (mode == GeneralPrintMode::Alpha &&
        (owner.current_plane < 0 || std::size_t(owner.current_plane) >= owner.planes.size()))
        throw std::invalid_argument("Invalid CEL print LAYP active General child");
    for (std::size_t i = owner.planes.size(); i-- > 0;) {
        budget.poll();
        budget.visit(1);
        const auto& p = owner.planes[i];
        const auto& source = *p.raster;
        if (source.width < 1 || source.height < 1 || source.width > retas::capacity::extent ||
            source.height > retas::capacity::extent ||
            std::int64_t(source.width) * source.height > retas::capacity::pixels ||
            source.color_order != (source.depth == 24   ? 4
                                   : source.depth >= 32 ? 3
                                                        : 0) ||
            source.width != p.common.width || source.height != p.common.height || source.depth != p.common.depth ||
            source.resolution != p.common.resolution)
            throw std::invalid_argument("Invalid CEL print General raster metadata");
        for (const auto& [tile, bytes] : source.tiles) {
            budget.poll();
            budget.visit(1);
            if (tile.x < 0 || tile.y < 0 || std::int64_t(tile.x) * 256 >= source.width ||
                std::int64_t(tile.y) * 256 >= source.height || !bytes || bytes->size() != source.tile_bytes())
                throw std::invalid_argument("Invalid CEL print General raster tile");
        }
        if (!p.common.flags[1])
            continue;
        if (mode == GeneralPrintMode::Inactive)
            continue;
        if (mode == GeneralPrintMode::Alpha) {
            if (i == std::size_t(owner.current_plane) && p.common.opacity_mode == 4 &&
                p.common.resolution == target.resolution)
                paint_general_alpha(target, owner, source, budget);
            continue;
        }
        const int scale = general_scale(p.common.resolution, target.resolution);
        if (!scale)
            continue;  // 63E860 has no leaf for other DPI selectors.
        const bool opaque = owner.common.opacity_mode == 2 && scale == 1;
        const auto density_value = opaque ? 255u : density(owner.common.opacity, 32);
        const auto material = p.common.flags[4] ? p.common.color : 0ull;
        if (scale > 1) {
            // Scaled wrappers only dispatch source1 and never fill missing blocks.
            if (source.depth != 1)
                continue;
            const auto effective =
                density_value | ((scale == 2 || scale == 4) && p.common.flags[4] ? unsigned(p.common.color >> 56) : 0u);
            const int width = source.width / scale + (scale == 2 && source.width % 2), height = source.height / scale,
                      side = 256 / scale;
            for (const auto& [tile, bytes] : source.tiles) {
                budget.poll();
                const auto left = std::max<std::int64_t>(std::int64_t(tile.x) * side, -std::int64_t(owner.common.x)),
                           top = std::max<std::int64_t>(std::int64_t(tile.y) * side, -std::int64_t(owner.common.y));
                const auto right = std::min({std::int64_t(tile.x + 1) * side, std::int64_t(width),
                                             std::int64_t(target.width) - owner.common.x}),
                           bottom = std::min({std::int64_t(tile.y + 1) * side, std::int64_t(height),
                                              std::int64_t(target.height) - owner.common.y});
                if (left >= right || top >= bottom)
                    continue;
                budget.visit(std::uint64_t(right - left) * std::uint64_t(bottom - top) * unsigned(scale * scale + 1));
                for (auto y = top; y < bottom; ++y) {
                    budget.poll();
                    for (auto x = left; x < right; ++x) {
                        const int sx = int(x * scale) % 256, sy = int(y * scale) % 256, shift = 8 - scale - sx % 8;
                        unsigned count{};
                        for (int row = 0; row < scale; ++row)
                            count += std::popcount((unsigned((*bytes)[std::size_t(sy + row) * 32 + sx / 8]) >> shift) &
                                                   ((1u << scale) - 1));
                        if (count) {
                            const int dx = int(x + owner.common.x), dy = int(y + owner.common.y);
                            const auto d = target.pixel(dx, dy),
                                       out = scaled_mask_behind_white(d, count, scale, effective, material);
                            if (out != d)
                                target.set_pixel(dx, dy, out);
                        }
                    }
                }
            }
            continue;
        }
        const auto paint = [&](std::int64_t left, std::int64_t top, std::int64_t right, std::int64_t bottom,
                               bool present) {
            left = std::max(left, -std::int64_t(owner.common.x));
            top = std::max(top, -std::int64_t(owner.common.y));
            right = std::min(right, std::int64_t(target.width) - owner.common.x);
            bottom = std::min(bottom, std::int64_t(target.height) - owner.common.y);
            if (left >= right || top >= bottom)
                return;
            budget.visit(std::uint64_t(right - left) * std::uint64_t(bottom - top));
            for (auto y = top; y < bottom; ++y) {
                budget.poll();
                for (auto x = left; x < right; ++x) {
                    const int dx = int(x + owner.common.x), dy = int(y + owner.common.y);
                    const auto d = target.pixel(dx, dy);
                    Pixel out;
                    if (opaque && !present)
                        out = opaque_missing(d, tables);
                    else if (source.depth == 1 || source.depth == 8)
                        out = mask_behind_white(d, unsigned(source.pixel(int(x), int(y)).a / 257), source.depth,
                                                density_value, material);
                    else if (source.depth == 24) {
                        if (!d.a || d.a == 65535 || !density_value)
                            continue;
                        const auto at = (std::size_t(y % 256) * 256 + std::size_t(x % 256)) * 3;
                        const auto& bytes = *source.tiles.at({int(x / 256), int(y / 256)});
                        if (at + 3 >= bytes.size())
                            throw std::invalid_argument("CEL print RGB24 coverage byte exceeds physical tile");
                        out = rgb24_behind_white(d, source.pixel(int(x), int(y)), bytes[at + 3], density_value);
                    } else if (source.depth != 32 && source.depth != 64)
                        continue;  // native depth switch defaults
                    else if (opaque)
                        out = opaque_present(d, source.pixel(int(x), int(y)), source.depth, 32, tables);
                    else
                        out = behind_white(d,
                                           raster_source(source.pixel(int(x), int(y)), source.depth, 32, density_value,
                                                         p.common.opacity_mode == 5, tables),
                                           32);
                    if (out != d)
                        target.set_pixel(dx, dy, out);
                }
            }
        };
        if (opaque) {
            // Selector1 also visits missing source blocks and forces100%.
            const auto left = std::max<std::int64_t>(0, -std::int64_t(owner.common.x)),
                       top = std::max<std::int64_t>(0, -std::int64_t(owner.common.y));
            const auto right = std::min<std::int64_t>(source.width, std::int64_t(target.width) - owner.common.x),
                       bottom = std::min<std::int64_t>(source.height, std::int64_t(target.height) - owner.common.y);
            if (left >= right || top >= bottom)
                continue;
            for (auto ty = top / 256; ty <= (bottom - 1) / 256; ++ty)
                for (auto tx = left / 256; tx <= (right - 1) / 256; ++tx) {
                    budget.poll();
                    budget.visit(1);
                    paint(tx * 256, ty * 256, std::min<std::int64_t>(source.width, (tx + 1) * 256),
                          std::min<std::int64_t>(source.height, (ty + 1) * 256),
                          source.tiles.contains({int(tx), int(ty)}));
                }
        } else
            for (const auto& [tile, bytes] : source.tiles) {
                (void)bytes;
                paint(std::int64_t(tile.x) * 256, std::int64_t(tile.y) * 256,
                      std::min<std::int64_t>(source.width, std::int64_t(tile.x + 1) * 256),
                      std::min<std::int64_t>(source.height, std::int64_t(tile.y + 1) * 256), true);
            }
    }
}
void paint_line(Raster& target, const Layer& owner, resolution_detail::Budget& budget,
                const adjust_render_detail::Tables* tables, CelPrintPlaneMode plane_mode, bool omit_transfer) {
    using namespace vector_render_detail;
    const bool temporary = owner.family == 0x20000200u;
    if (!std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 || owner.common.opacity < 0 ||
        owner.common.opacity > 100)
        throw std::invalid_argument("Unsupported CEL print Line owner");
    std::uint64_t wire = owner.specific.size();
    for (const auto& p : owner.planes) {
        budget.poll();
        wire += p.specific.size();
    }
    if (wire > (modal_detail::max_bytes - budget.bytes) / 16)
        throw std::length_error("CEL print Line source storage exceeds limits");
    const auto validations = std::max<std::size_t>(owner.planes.size(), 1);
    if (wire > (modal_detail::max_work - budget.work) / validations)
        throw std::length_error("CEL print Line source work exceeds limits");
    budget.visit(wire * validations);
    // Decode and admit every sibling before filtering visibility. Ordinary
    // owners use Common RGB/Raster8; Temp uses its independent normal1 LC cache.
    auto planes = decode_stored_line_planes(owner);
    budget.poll();
    const VectorRenderContext context{
        owner.common.width, owner.common.height, owner.common.depth, owner.common.resolution, 16, {},
        std::nullopt,       temporary ? 1u : 2u};
    budget.allocate(sizeof(Layer) + sizeof(Plane) + sizeof(Raster));
    const auto costs = temporary
                           ? stored_line_output_costs(planes, context, StoredLineOutputSampling::Plain1x,
                                                      {budget.bytes, budget.work}, budget.stop)
                           : stored_line_print_cache_costs(planes, context, {budget.bytes, budget.work}, budget.stop);
    budget.bytes = costs.storage;
    budget.work = costs.work;
    if (!owner.runtime_vector_cache_present)
        return;  // 62D940 skips even owner2 when +100 is null.
    const int columns = (context.width + 255) / 256, rows = (context.height + 255) / 256;
    budget.allocate(std::uint64_t(columns) * rows * 128);  // fresh owner-cache block metadata
    std::uint64_t reserved{};
    for (auto& p : planes) {
        reserved += p.reserved_storage;
        p.reserved_storage = 0;
    }
    for (std::size_t i = planes.size(); i-- > 0;)
        if (!owner.planes[i].common.flags[1])
            planes.erase(planes.begin() + i);
    if (!planes.empty())
        planes.front().reserved_storage = reserved;
    // A small transient carrier reuses the ordinary typed cache transfer;
    // owner XY/density/mode are applied exactly once, outside cache generation.
    Layer carrier;
    carrier.common.x = owner.common.x;
    carrier.common.y = owner.common.y;
    carrier.common.resolution = context.resolution;
    carrier.common.opacity = owner.common.opacity;
    carrier.common.opacity_mode = owner.common.opacity_mode;
    carrier.planes.emplace_back();
    auto& p = carrier.planes.back();
    p.common.width = owner.common.width;
    p.common.height = owner.common.height;
    p.common.depth = context.depth;
    p.common.resolution = context.resolution;
    p.raster = temporary ? render_stored_temp_print_cache(planes, context, budget.stop)
                         : render_stored_line_print_cache(planes, context, budget.stop);
    // 620ED0's fresh-load62E820 pass write-locks every logical block. Preserve
    // transparent-white backing even without ink, including full edge padding.
    // Dense pixel storage is already reserved by the cache preparation above.
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x) {
            budget.poll();
            if (!p.raster->tiles.contains({x, y})) {
                budget.visit(65536);
                p.raster->set_pixel(x * 256, y * 256, {});
            }
        }
    budget.poll();
    // 62D940 omits ordinary Line/Vert while global LAYP is on; Temp is
    // exempt and keeps its colored cache terminal. Fresh-load admission and
    // cache preparation above remain complete even for an omitted transfer.
    if (omit_transfer || (plane_mode == CelPrintPlaneMode::LayerPalette && !temporary))
        return;
    paint_general(target, carrier, budget, tables);
}
void paint_vector_paint(Raster& target, const Layer& owner, resolution_detail::Budget& budget,
                        const adjust_render_detail::Tables* tables, bool omit_transfer) {
    if (!std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 || owner.common.opacity < 0 ||
        owner.common.opacity > 100)
        throw std::invalid_argument("Unsupported CEL print Paint owner");
    std::uint64_t wire = owner.specific.size();
    for (const auto& p : owner.planes) {
        budget.poll();
        wire += p.specific.size();
    }
    const auto validations = std::max<std::size_t>(owner.planes.size(), 1);
    if (wire > (modal_detail::max_bytes - budget.bytes) / 16)
        throw std::length_error("CEL print Paint source storage exceeds limits");
    if (wire > (modal_detail::max_work - budget.work) / validations)
        throw std::length_error("CEL print Paint source work exceeds limits");
    budget.allocate(wire * 16 + sizeof(Layer) + sizeof(Plane) + sizeof(Raster));
    budget.visit(wire * validations);
    const VectorRenderContext context{
        owner.common.width, owner.common.height, owner.common.depth, owner.common.resolution, 16, {}, std::nullopt, 2};
    vector_render_detail::StoredLineCacheCosts costs{budget.bytes, budget.work};
    auto cache = vector_render_detail::paint_cache_for_print(owner, context, costs, budget.stop);
    budget.bytes = costs.storage;
    budget.work = costs.work;
    if (!cache)
        return;
    Layer carrier;
    carrier.common.x = owner.common.x;
    carrier.common.y = owner.common.y;
    carrier.common.resolution = context.resolution;
    carrier.common.opacity = owner.common.opacity;
    carrier.common.opacity_mode = owner.common.opacity_mode;
    carrier.planes.emplace_back();
    auto& p = carrier.planes.back();
    p.common.flags[1] = 1;
    p.common.opacity_mode = 1;
    p.common.width = owner.common.width;
    p.common.height = owner.common.height;
    p.common.depth = context.depth;
    p.common.resolution = context.resolution;
    p.raster = std::move(*cache);
    budget.poll();
    if (!omit_transfer)
        paint_general(target, carrier, budget, tables);
}
void paint_ruler(Raster& target, const Layer& owner, resolution_detail::Budget& budget,
                 const adjust_render_detail::Tables* tables, bool omit_transfer) {
    if (!std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 || owner.common.opacity < 0 ||
        owner.common.opacity > 100)
        throw std::invalid_argument("Unsupported CEL print Ruler owner");
    std::uint64_t wire = owner.specific.size();
    for (const auto& p : owner.planes) {
        budget.poll();
        wire += p.specific.size();
    }
    const auto validations = std::max<std::size_t>(owner.planes.size(), 1);
    if (wire > (modal_detail::max_bytes - budget.bytes) / 16)
        throw std::length_error("CEL print Ruler source storage exceeds limits");
    if (wire > (modal_detail::max_work - budget.work) / validations)
        throw std::length_error("CEL print Ruler source work exceeds limits");
    budget.visit(wire * validations);
    budget.poll();
    auto planes = decode_vector_ruler_geometries(owner);
    budget.poll();
    const VectorRenderContext context{
        owner.common.width, owner.common.height, owner.common.depth, owner.common.resolution, 16, {}, std::nullopt, 2};
    budget.allocate(sizeof(Layer) + sizeof(Plane) + sizeof(Raster));
    const auto preceding_work = budget.work;
    const auto costs =
        vector_render_detail::ruler_output_costs(planes, context, {budget.bytes, budget.work}, budget.stop);
    budget.bytes = costs.storage;
    budget.work = costs.work;
    if (!owner.runtime_vector_cache_present)
        return;
    budget.visit(costs.work - preceding_work);  // cost admission and render both prepare
    const int columns = (context.width + 255) / 256, rows = (context.height + 255) / 256;
    budget.allocate(std::uint64_t(columns) * rows * 128);
    std::uint64_t reserved{};
    for (auto& p : planes) {
        reserved += p.reserved_storage;
        p.reserved_storage = 0;
    }
    for (std::size_t i = planes.size(); i-- > 0;)
        if (!owner.planes[i].common.flags[1])
            planes.erase(planes.begin() + i);
    if (!planes.empty())
        planes.front().reserved_storage = reserved;
    Layer carrier;
    carrier.common.x = owner.common.x;
    carrier.common.y = owner.common.y;
    carrier.common.resolution = context.resolution;
    carrier.common.opacity = owner.common.opacity;
    carrier.common.opacity_mode = owner.common.opacity_mode;
    carrier.planes.emplace_back();
    auto& p = carrier.planes.back();
    p.common.flags[1] = 1;
    p.common.opacity_mode = 1;
    p.common.width = owner.common.width;
    p.common.height = owner.common.height;
    p.common.depth = context.depth;
    p.common.resolution = context.resolution;
    p.raster = render_vector_ruler_geometries(planes, context, budget.stop);
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x) {
            budget.poll();
            if (!p.raster->tiles.contains({x, y})) {
                budget.visit(65536);
                p.raster->set_pixel(x * 256, y * 256, {});
            }
        }
    budget.poll();
    if (!omit_transfer)
        paint_general(target, carrier, budget, tables);
}
void paint_shape(Raster& target, const Layer& owner, resolution_detail::Budget& budget,
                 const adjust_render_detail::Tables* tables, bool omit_transfer) {
    if (!std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 || owner.common.opacity < 0 ||
        owner.common.opacity > 100)
        throw std::invalid_argument("Unsupported CEL print Shape owner");
    std::uint64_t wire = owner.specific.size();
    for (const auto& p : owner.planes) {
        budget.poll();
        wire += p.specific.size();
    }
    const auto validations = std::max<std::size_t>(owner.planes.size(), 1);
    if (wire > (modal_detail::max_bytes - budget.bytes) / 16)
        throw std::length_error("CEL print Shape source storage exceeds limits");
    if (wire > (modal_detail::max_work - budget.work) / validations)
        throw std::length_error("CEL print Shape source work exceeds limits");
    budget.visit(wire * validations);
    budget.poll();
    auto planes = decode_vector_shape_geometries(owner);
    budget.poll();
    const VectorRenderContext context{
        owner.common.width, owner.common.height, owner.common.depth, owner.common.resolution, 16, {}, std::nullopt, 2};
    budget.allocate(sizeof(Layer) + sizeof(Plane) + sizeof(Raster));
    const auto preceding_work = budget.work;
    const auto costs =
        vector_render_detail::shape_output_costs(planes, context, {budget.bytes, budget.work}, budget.stop);
    budget.bytes = costs.storage;
    budget.work = costs.work;
    if (!owner.runtime_vector_cache_present)
        return;
    budget.visit(costs.work - preceding_work);  // cost admission and render both prepare
    const int columns = (context.width + 255) / 256, rows = (context.height + 255) / 256;
    budget.allocate(std::uint64_t(columns) * rows * 128);
    std::uint64_t reserved{};
    for (auto& p : planes) {
        reserved += p.reserved_storage;
        p.reserved_storage = 0;
    }
    for (std::size_t i = planes.size(); i-- > 0;)
        if (!owner.planes[i].common.flags[1])
            planes.erase(planes.begin() + i);
    if (!planes.empty())
        planes.front().reserved_storage = reserved;
    Layer carrier;
    carrier.common.x = owner.common.x;
    carrier.common.y = owner.common.y;
    carrier.common.resolution = context.resolution;
    carrier.common.opacity = owner.common.opacity;
    carrier.common.opacity_mode = owner.common.opacity_mode;
    carrier.planes.emplace_back();
    auto& p = carrier.planes.back();
    p.common.flags[1] = 1;
    p.common.opacity_mode = 1;
    p.common.width = owner.common.width;
    p.common.height = owner.common.height;
    p.common.depth = context.depth;
    p.common.resolution = context.resolution;
    p.raster = render_vector_shape_geometries(planes, context, budget.stop);
    for (int y = 0; y < rows; ++y)
        for (int x = 0; x < columns; ++x) {
            budget.poll();
            if (!p.raster->tiles.contains({x, y})) {
                budget.visit(65536);
                p.raster->set_pixel(x * 256, y * 256, {});
            }
        }
    budget.poll();
    if (!omit_transfer)
        paint_general(target, carrier, budget, tables);
}
}  // namespace
std::optional<cel_print_detail::PreparedImage> cel_print_detail::prepare(const DocumentData& data,
                                                                         CelPrintTextFonts provider, FrameColors colors,
                                                                         std::stop_token stop) {
    return prepare(data, provider, colors, CelPrintPlaneMode::Color, stop);
}
std::optional<cel_print_detail::PreparedImage> cel_print_detail::prepare(const DocumentData& data,
                                                                         CelPrintTextFonts provider, FrameColors colors,
                                                                         CelPrintPlaneMode plane_mode,
                                                                         std::stop_token stop) {
    return prepare(data, provider, colors, plane_mode, {}, stop);
}
std::optional<cel_print_detail::PreparedImage>
cel_print_detail::prepare(const DocumentData& data, CelPrintTextFonts provider, FrameColors colors,
                          CelPrintPlaneMode plane_mode, std::span<const std::uint32_t> excluded, std::stop_token stop) {
    if (plane_mode != CelPrintPlaneMode::Color && plane_mode != CelPrintPlaneMode::LayerPalette)
        throw std::invalid_argument("Invalid CEL print plane mode");
    modal_detail::poll(stop);
    if (provider != CelPrintTextFonts::None && provider != CelPrintTextFonts::Platform)
        throw std::invalid_argument("Invalid CEL print Text font provider");
    if (excluded.size() > retas::capacity::count)
        throw std::length_error("CEL print NotPrint list count overflow");
    if (data.layers.empty())
        return {};
    for (const auto& owner : data.layers) {
        if (owner.opaque)
            return {};
        if (owner.family == 0x10000100u) {
            if (!general_depth(owner.common.depth))
                return {};
            for (const auto& p : owner.planes)
                if (p.opaque || p.family != 0x10000001u || !p.raster || !general_depth(p.common.depth) ||
                    !general_depth(p.raster->depth))
                    return {};
        } else if (owner.family == 0x40000200u) {
            for (const auto& p : owner.planes)
                if (p.opaque || p.raster || p.family != 0x40000010u)
                    return {};
        } else if (owner.family == 0x40001000u) {
            for (const auto& p : owner.planes)
                if (p.opaque || p.raster || (p.family != 0x40001008u && p.family != 0x40002008u))
                    return {};
        } else if (paint_owner(owner.family)) {
            if (owner.common.depth != 32 && owner.common.depth != 64)
                return {};
            for (const auto& p : owner.planes)
                if (p.opaque || p.raster ||
                    (p.family != 0x21110001u && p.family != 0x21120001u && p.family != 0x21210001u &&
                     p.family != 0x21220001u && p.family != 0x22100001u && p.family != 0x22100002u))
                    return {};
        } else if (owner.family == 0x40002000u) {
            if (owner.common.depth != 32 && owner.common.depth != 64)
                return {};
            for (const auto& p : owner.planes)
                if (p.opaque || p.raster ||
                    (p.family != 0x40000002u && p.family != 0x21110001u && p.family != 0x21120001u &&
                     p.family != 0x21210001u && p.family != 0x21220001u && p.family != 0x22100001u &&
                     p.family != 0x22100002u))
                    return {};
        } else if (owner.family == 0x40004000u) {
            if (owner.common.depth != 32 && owner.common.depth != 64)
                return {};
            for (const auto& p : owner.planes)
                if (p.opaque || p.raster ||
                    (p.family != 0x40000001u && p.family != 0x21110001u && p.family != 0x21120001u &&
                     p.family != 0x21210001u && p.family != 0x21220001u))
                    return {};
        } else if (line_owner(owner.family)) {
            if (owner.common.depth != 32 && owner.common.depth != 64)
                return {};
            for (const auto& p : owner.planes) {
                const bool vert = p.family == 0x21210001u || p.family == 0x21220001u;
                const bool pure = owner.family == 0x20000200u && (p.family == 0x21110001u || p.family == 0x21120001u);
                if (p.opaque || p.raster || (!vert && !pure))
                    return {};
            }
        } else {
            if (owner.family != 0x40000800u && owner.family != 0x48040800u)
                return {};
            for (const auto& plane : owner.planes)
                if (plane.opaque || plane.family != 0x40000004u || plane.raster)
                    return {};
        }
    }
    if (plane_mode == CelPrintPlaneMode::LayerPalette && data.current_layer >= 0 &&
        std::size_t(data.current_layer) >= data.layers.size())
        throw std::invalid_argument("Invalid CEL print LAYP active owner");
    if (data.unrestored_external_content)
        throw std::invalid_argument("CEL print source has unrestored external content");
    const int width = data.base.width(), height = data.base.height();
    const double dpi = data.base.dpi;
    if (width < 1 || height < 1 || width > 20000 || height > 20000 || !std::isfinite(dpi) || dpi < 1 || dpi > 9600)
        throw std::invalid_argument("Invalid CEL print Text page");
    for (const auto& owner : data.layers)
        if (owner.family == 0x10000100u)
            for (const auto& p : owner.planes) {
                if (!std::isfinite(p.common.resolution) || p.common.resolution <= 0)
                    throw std::invalid_argument("Invalid CEL print General child DPI");
            }
    resolution_detail::Budget budget{0, 0, stop};
    modal_detail::data_charge(data, budget.bytes);
    std::vector<std::uint8_t> retained;
    if (!excluded.empty()) {
        budget.allocate(excluded.size_bytes() + data.layers.size());
        if (data.layers.size() > (modal_detail::max_work - budget.work) / excluded.size())
            throw std::length_error("CEL print NotPrint membership work overflow");
        budget.visit(std::uint64_t(data.layers.size()) * excluded.size());
        retained.resize(data.layers.size());
        for (std::size_t i = 0; i < data.layers.size(); ++i) {
            budget.poll();
            retained[i] = std::find(excluded.begin(), excluded.end(), data.layers[i].family) == excluded.end();
        }
    }
    const auto tiles = std::uint64_t((width + 255) / 256) * ((height + 255) / 256);
    budget.allocate(sizeof(Raster) + tiles * (65536 * 4 + 128));
    budget.visit(std::uint64_t(width) * height);
    // Print's zero packet does not clear prebound owner +F0/+F4/+F8 tables.
    // Bind against the complete saved stack before any drawing/owner skipping.
    const auto remaps = adjust_render_detail::prepare(data, budget.bytes, budget.work, stop);
    auto frames = prepare_frames(data, colors, budget, retained);
    Raster result(width, height, 32, dpi);
    std::unique_ptr<TextFontBackend> fonts;
    std::uint64_t padded_pixels{};
    // 448620 collects owners without a visibility gate;448720 visits them in
    // reverse with a zeroed packet and no owner-mode stack termination.
    for (std::size_t i = data.layers.size(); i-- > 0;) {
        const auto& owner = data.layers[i];
        if (owner.family == 0x40000200u || owner.family == 0x40001000u)
            continue;  // Frame draws in a later pass.
        const bool include = retained.empty() || retained[i];
        const auto* tables = remaps.empty() ? nullptr : remaps[i].get();
        if (owner.family == 0x10000100u) {
            const auto mode =
                !include ? GeneralPrintMode::Inactive
                : plane_mode == CelPrintPlaneMode::Color
                    ? GeneralPrintMode::Color
                    : (data.current_layer >= 0 && i == std::size_t(data.current_layer) ? GeneralPrintMode::Alpha
                                                                                       : GeneralPrintMode::Inactive);
            paint_general(result, owner, budget, tables, mode);
            continue;
        }
        if (line_owner(owner.family)) {
            paint_line(result, owner, budget, tables, plane_mode, !include);
            continue;
        }
        if (paint_owner(owner.family) || owner.family == 0x40004000u || owner.family == 0x40002000u) {
            const bool omit_transfer = !include || plane_mode == CelPrintPlaneMode::LayerPalette;
            // 62E720 tests active child/mode before its cache-null gate. Every
            // child in these certified vector domains fails CRasterPlane RTTI;
            // refuse that native NULL dereference even for hidden/null caches.
            if (include && plane_mode == CelPrintPlaneMode::LayerPalette && data.current_layer >= 0 &&
                i == std::size_t(data.current_layer)) {
                if (owner.current_plane < 0 || std::size_t(owner.current_plane) >= owner.planes.size())
                    throw std::invalid_argument("Invalid CEL print LAYP active vector child");
                if (owner.planes[owner.current_plane].common.opacity_mode == 4)
                    throw std::invalid_argument("CEL print LAYP active vector child is not a Raster plane");
            }
            if (paint_owner(owner.family))
                paint_vector_paint(result, owner, budget, tables, omit_transfer);
            else if (owner.family == 0x40004000u)
                paint_ruler(result, owner, budget, tables, omit_transfer);
            else
                paint_shape(result, owner, budget, tables, omit_transfer);
            continue;
        }
        for (std::size_t p = owner.planes.size(); p-- > 0;) {
            budget.poll();
            const auto& plane = owner.planes[p];
            if (!plane.common.flags[1])
                continue;
            if (plane.specific.size() > retas::capacity::bytes)
                throw std::length_error("CEL print Text payload size overflow");
            budget.allocate(plane.specific.size() * 64ull + 4096);
            budget.visit(plane.specific.size());
            const auto parameters = decode_text_parameters(plane.specific);
            if (parameters.text.empty() || !parameters.text.front())
                continue;
            if (!std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 || owner.common.opacity < 0 ||
                owner.common.opacity > 100)
                throw std::invalid_argument("Unsupported CEL print Text owner");
            if (!include)
                continue;
            if (provider != CelPrintTextFonts::Platform)
                throw std::invalid_argument("CEL print Text requires explicit platform fonts");
            if (!fonts)
                fonts = std::make_unique<TextFontBackend>();
            const auto image = text_font_detail::export_masks(*fonts, owner, plane, dpi, budget, padded_pixels);
            const auto view = text_font_detail::zero_placement_masks(owner, plane, image, budget);
            text_font_detail::admit_display_masks(view, budget);
            text_font_detail::paint_display_masks(result, view, owner.common.opacity, {}, stop);
        }
    }
    return cel_print_detail::PreparedImage{std::move(result), budget, std::move(frames)};
}
void cel_print_detail::draw_frames(std::span<const FrameSegment> frames, int document_width, int document_height,
                                   int width, int height, resolution_detail::Budget& budget,
                                   const std::function<Pixel(int, int)>& read,
                                   const std::function<void(int, int, Pixel)>& write) {
    if (document_width < 1 || document_height < 1 || width < 1 || height < 1)
        throw std::invalid_argument("Invalid CEL print Frame target");
    const auto map = [&](FramePoint p) {
        const auto x = std::trunc(double(p.x) * width / document_width),
                   y = std::trunc(double(p.y) * height / document_height);
        if (!std::isfinite(x) || !std::isfinite(y) || x < INT32_MIN || x > INT32_MAX || y < INT32_MIN || y > INT32_MAX)
            throw std::invalid_argument("CEL print Frame coordinate overflow");
        return FramePoint{int(x), int(y)};
    };
    for (const auto& segment : frames) {
        budget.poll();
        auto a = map(segment.first);
        const auto b = map(segment.last);
        const auto dx = std::abs(std::int64_t(b.x) - a.x), dy = std::abs(std::int64_t(b.y) - a.y),
                   major = std::max(dx, dy), minor = std::min(dx, dy);
        budget.visit(std::uint64_t(major) + 2);
        auto error = 2 * minor - major;
        const int sx = a.x < b.x ? 1 : -1, sy = a.y < b.y ? 1 : -1;
        for (std::int64_t i = 0; i <= std::max<std::int64_t>(1, major); ++i) {
            if (!(i % 512))
                budget.poll();
            if (a.x >= 0 && a.x < width && a.y >= 0 && a.y < height) {
                auto color = segment.color;
                if (segment.behind) {
                    auto old = read(a.x, a.y);
                    if (!old.a)
                        old = {};
                    const unsigned alpha = color.a / 257, remaining = 255 - old.a / 257,
                                   weight = ((alpha + 1) * remaining) >> 8;
                    const auto channel = [&](unsigned d, unsigned s) {
                        return unsigned(std::max(0, int(d / 257) - int(((255 - s / 257) * weight) >> 8)));
                    };
                    color = Pixel::rgba8(channel(old.r, color.r), channel(old.g, color.g), channel(old.b, color.b),
                                         255 - (((255 - alpha) * remaining) >> 8));
                }
                write(a.x, a.y, color);
            }
            if (i == std::max<std::int64_t>(1, major))
                break;
            if (!major)
                continue;
            if (error >= 0) {
                if (dx >= dy)
                    a.y += sy;
                else
                    a.x += sx;
                error += 2 * (minor - major);
            } else
                error += 2 * minor;
            if (dx >= dy)
                a.x += sx;
            else
                a.y += sy;
        }
    }
}
void cel_print_detail::finish(Raster& result, resolution_detail::Budget& budget) {
    // 448320 keeps raw complement RGB for nonzero alpha and writes white for A0.
    for (int y = 0; y < result.height; ++y) {
        budget.poll();
        for (int x = 0; x < result.width; ++x) {
            auto color = result.pixel(x, y);
            if (!color.a)
                color = {};
            color.a = 65535;
            result.set_pixel(x, y, color);
        }
    }
}
std::optional<Raster> render_cel_text_print_image(const DocumentData& data, CelPrintTextFonts provider,
                                                  std::stop_token stop) {
    return render_cel_text_print_image(data, provider, CelPrintPlaneMode::Color, stop);
}
std::optional<Raster> render_cel_text_print_image(const DocumentData& data, CelPrintTextFonts provider,
                                                  CelPrintPlaneMode plane_mode, std::stop_token stop) {
    return render_cel_text_print_image(data, provider, plane_mode, {}, stop);
}
std::optional<Raster> render_cel_text_print_image(const DocumentData& data, CelPrintTextFonts provider,
                                                  CelPrintPlaneMode plane_mode, std::span<const std::uint32_t> excluded,
                                                  std::stop_token stop) {
    auto prepared = cel_print_detail::prepare(data, provider, {}, plane_mode, excluded, stop);
    if (!prepared)
        return {};
    auto& image = prepared->pixels;
    cel_print_detail::draw_frames(
        prepared->frames, image.width, image.height, image.width, image.height, prepared->budget,
        [&](int x, int y) { return image.pixel(x, y); }, [&](int x, int y, Pixel p) { image.set_pixel(x, y, p); });
    cel_print_detail::finish(image, prepared->budget);
    prepared->budget.poll();
    return std::move(image);
}
}  // namespace retas
