#include "finish_export.hpp"
#include "../media/bake.hpp"
#include "../../io/cel/attached_effects.hpp"
#include "../drawing_planes.hpp"
#include "../render/lettering.hpp"
#include "../../vector/edit/vector_line_paint_convert.hpp"
#include "../../vector/render/vector_stored_line.hpp"
#include "../../vector/vector_direct_context.hpp"
#include "../../canvas/raster/native_raster_copy.hpp"
#include "retas/brush/engine.hpp"
#include "retas/joint_line.hpp"
#include "retas/layer_plane.hpp"
#include "retas/retas_resources.hpp"
#include "retas/studio/color.hpp"
#include "retas/vector_color_metadata.hpp"
#include <algorithm>
#include <bit>
#include <cmath>

namespace retas::studio::finish {
namespace {
using C = RasterExportCategory;
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("finish.cancelled");
}
bool included(const Style& style, C type) {
    return style.include[std::size_t(type)];
}
void recolor(Layer& owner, unsigned color) {
    for (auto& plane : owner.planes) {
        if (plane.family == 0x21210001 || plane.family == 0x11210001)
            plane.common.color = pack_ink(color);
    }
}
void join(DocumentData& data, std::size_t index, double gap, std::stop_token stop) {
    if (!std::isfinite(gap) || gap < 0)
        throw std::invalid_argument("finish.gap_error");
    if (gap == 0)
        return;
    JointLineSettings settings;
    settings.gap_mm = gap;
    data.current_layer = int(index);
    auto& layer = data.layers[index];
    for (auto& p : layer.planes)
        p.common.flags[2] = p.family == 0x21210001 || p.family == 0x21220001;
    auto result = apply_joint_line(data, settings, true, {}, {}, {}, stop, LineEditCaller::Menu);
    poll(stop);
    if (!result.handled)
        throw std::runtime_error(result.error);
}
// Convert the drawing graph into a Paint owner with editable line references
// and a Border graph. The source pools always belong to the export snapshot.
Layer vector_paint(const Layer& source, const BaseInfo& base, int ox, int oy, std::stop_token stop) {
    using namespace vector_graph_detail;
    LayerCreateOptions make;
    make.family = 0x21200000u;
    make.name = source.common.name;
    auto target = make_layer(base, make);
    auto input = decode_vector_line_archive(source);
    auto graph = decode_vector_paint_archive(target);
    vector_line_paint_detail::ConversionSettings copy;
    auto delta = [](int at, int crop) {
        const auto n = std::int64_t(at) - crop;
        if (std::abs(n) > capacity::extent)
            throw std::invalid_argument("finish.geometry");
        return int(n * 16);
    };
    copy.translation = {delta(source.common.x, ox), delta(source.common.y, oy)};
    std::vector<int> lines;
    for (std::size_t i = 0; i < source.planes.size(); ++i) {
        const auto& p = source.planes[i];
        if (!p.common.flags[1] || p.raster)
            continue;
        if (p.family != 0x21210001 && p.family != 0x21220001)
            throw std::invalid_argument("finish.vector_error");
        auto ids = vector_line_plane_references(p);
        if (ids.empty())
            continue;
        std::size_t child = 1;
        if (p.family == 0x21220001) {
            child = target.planes.size();
            target.planes.push_back(make_plane(target, 0x21120001, p.common.name, p.common.color));
        }
        copy.planes.emplace(i, child);
        lines.insert(lines.end(), ids.begin(), ids.end());
    }
    if (!lines.empty()) {
        std::uint64_t wire = target.specific.size(), nodes = graph.regions.size(),
                      references = graph.border.regions.size();
        std::uint64_t storage{}, work{};
        Editor editor(graph.base, &graph, target, BorderOwnerTag{}, wire, nodes, references, storage, work, stop);
        editor.repair_in_plane_order = true;
        vector_boundary_detail::Integrator integrator(editor);
        vector_line_paint_detail::convert_lines(integrator, input, source, lines, copy);
        store_vector_paint_archive(target, graph);
    }
    return target;
}
Raster material_lines(const DocumentData& data, int left, int top, int width, int height, bool binary, unsigned level,
                      std::stop_token stop) {
    PreviewOptions options;
    options.drawing_vector_antialias = true;
    PreviewScene scene(data, nullptr, {}, options);
    Raster out(width, height, 32, data.base.dpi);
    for (int y = 0; y < height; y += Raster::tile_side) {
        poll(stop);
        const int rows = std::min(Raster::tile_side, height - y);
        auto band = scene.render_layers({left, top + y, width, rows});
        for (int j = 0; j < rows; ++j)
            for (int x = 0; x < width; ++x) {
                auto p = band.pixels()[std::size_t(j) * width + x];
                if (!p.a || (binary && p.a < 255 - level))
                    continue;
                auto straight = [&](unsigned c) {
                    return 255u - (std::min(255 - c, unsigned(p.a)) * 255u + p.a / 2) / p.a;
                };
                out.set_pixel(x, j + y, Pixel::rgba8(straight(p.r), straight(p.g), straight(p.b), binary ? 255 : p.a));
            }
    }
    return out;
}
Raster bitmap_coverage(const Raster& source, const BaseInfo& base, int dx, int dy, std::stop_token stop) {
    Raster mask(base.width(), base.height(), 32, base.dpi);
    // At the native 8x pitch one byte is exactly one output pixel wide.
    // Its eight vertically adjacent bytes encode all 64 subpixel samples.
    constexpr int side = Raster::tile_side / 8;
    for (const auto& [key, tile] : source.tiles) {
        poll(stop);
        if (!tile || tile->size() != source.tile_bytes() || key.x < 0 || key.y < 0 ||
            key.x > (source.width - 1) / Raster::tile_side || key.y > (source.height - 1) / Raster::tile_side)
            throw std::invalid_argument("finish.geometry");
        const auto& bits = *tile;
        for (int row = 0; row < side; ++row) {
            const auto sy = key.y * side + row;
            const auto y = std::int64_t(sy) + dy;
            if (sy >= source.height / 8 || y < 0 || y >= mask.height)
                continue;
            for (int column = 0; column < side; ++column) {
                const auto sx = key.x * side + column;
                const auto x = std::int64_t(sx) + dx;
                if (sx >= source.width / 8 || x < 0 || x >= mask.width)
                    continue;
                unsigned count{};
                for (int j = 0; j < 8; ++j)
                    count += std::popcount(bits[(row * 8 + j) * side + column]);
                if (count)
                    mask.set_pixel(int(x), int(y), Pixel::rgba8(0, 0, 0, (count * 255) >> 6));
            }
        }
    }
    return mask;
}

// A threshold or ink change does not change the coverage. Keep only the
// non-empty tiles for the selected drawing at its final pixel pitch.
std::vector<Raster> line_coverage(const Layer& layer, const BaseInfo& base, int left, int top, std::stop_token stop) {
    using namespace vector_render_detail;
    const bool vector = layer.family == 0x22100000 || layer.family == 0x24400000;
    std::vector<StoredLinePlane> planes;
    if (vector)
        planes = decode_drawing_output_planes(layer);
    std::vector<Raster> masks(layer.planes.size());
    Layer placement;
    placement.common.resolution = layer.common.resolution;
    auto shifted = [](int value, int offset) {
        const auto n = std::int64_t(value) - offset;
        if (n < INT32_MIN || n > INT32_MAX)
            throw std::invalid_argument("finish.geometry");
        return int(n);
    };
    placement.common.x = shifted(layer.common.x, left);
    placement.common.y = shifted(layer.common.y, top);
    auto context = direct_output_context(placement, {0, 0, base.width(), base.height()}, base.dpi, 32, 4);
    StoredLineCacheCosts costs;
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        poll(stop);
        const auto& child = layer.planes[i];
        if (!child.common.flags[1])
            continue;
        if (child.raster) {
            masks[i] = bitmap_coverage(*child.raster, base, placement.common.x, placement.common.y, stop);
            continue;
        }
        auto& plane = planes.at(i);
        if (plane.lines.strokes.empty())
            continue;
        for (auto& line : plane.lines.strokes)
            line.color = pack_ink(0);
        masks[i] = render_stored_line_direct_4x({&plane, 1}, context, std::array<std::uint8_t, 1>{1}, costs, stop);
    }
    return masks;
}

Layer raster_lines(const Layer& layer, const BaseInfo& base, int left, int top, const Style& style, Sample* sample,
                   std::stop_token stop) {
    const bool vector = layer.family == 0x22100000 || layer.family == 0x24400000;
    const bool correction = layer.family == 0x24400000 || layer.family == 0x14002000;
    const bool monochrome = vector ? style.vectors == VectorMode::Binary : style.binary_raster;
    LayerCreateOptions make;
    make.name = layer.common.name;
    make.family = correction ? 0x10000100 : monochrome ? 0x11000800 : 0x11001000;
    auto target = make_layer(base, make);
    std::vector<Raster> local;
    auto& masks = sample ? sample->coverage[layer.common.runtime_identity] : local;
    if (masks.empty())
        masks = line_coverage(layer, base, left, top, stop);
    for (std::size_t i = 0; i < layer.planes.size(); ++i) {
        const auto& plane = layer.planes[i];
        const bool binary = plane.raster ? style.binary_raster : style.vectors == VectorMode::Binary;
        const auto threshold = 255 - (plane.raster ? style.raster_level : style.vector_level);
        const auto color = plane.raster && !plane.common.flags[4] ? pack_ink(0) : plane.common.color;
        const bool main = (plane.family == 0x21210001 || plane.family == 0x11210001) && !correction;
        auto& out = *target.planes[main].raster;
        for (const auto& [key, tile] : masks.at(i).tiles) {
            poll(stop);
            auto& block = out.tiles[key];
            if (!block)
                block = std::make_shared<Bytes>(out.tile_bytes(), 0);
            auto& to = *block;
            const auto& from = *tile;
            for (std::size_t n = 0; n < from.size(); n += 4) {
                const auto a = from[n + 3];
                if (!a || (binary && a < threshold))
                    continue;
                auto value =
                    Pixel::rgba8((color >> 8) & 255, (color >> 24) & 255, (color >> 40) & 255, binary ? 255 : a);
                if (to[n + 3] && !binary) {
                    const auto old = Pixel::rgba8(to[n + 2], to[n + 1], to[n], to[n + 3]);
                    value = raster_copy_detail::writeback_pixel(old, value, 32, false);
                }
                to[n] = value.b >> 8;
                to[n + 1] = value.g >> 8;
                to[n + 2] = value.r >> 8;
                to[n + 3] = value.a >> 8;
            }
        }
    }
    for (auto& p : target.planes) {
        if (layer.common.opacity < 100) {
            for (auto& [_, tile] : p.raster->tiles) {
                poll(stop);
                auto& pixels = *tile;
                for (std::size_t n = 3; n < pixels.size(); n += 4)
                    pixels[n] = std::uint8_t(pixels[n] * layer.common.opacity / 100);
            }
        }
        p.pixels_changed = p.raster_modified = true;
    }
    return target;
}

DocumentData prepare_art(DocumentData data, const Style& style, bool margins, NativePreferenceEncoding enc,
                         std::stop_token stop, Sample* sample) {
    poll(stop);
    if (data.encoded_reference)
        data = data.materialize_reference(stop);
    if (data.unrestored_external_content)
        throw std::invalid_argument("finish.unrestored");
    if (style.raster_level > 255 || style.vector_level > 255)
        throw std::invalid_argument("finish.level_error");
    // Text uses the same glyph rasterizer as the sheets visible in the editor.
    std::erase_if(data.layers, [&](const auto& l) {
        return (l.family == lettering::normal && !included(style, C::Text)) ||
               (l.family == lettering::indication && (!included(style, C::Indicate) || !included(style, C::Text))) ||
               (l.family == 0x40020000 && !included(style, C::VanishingPoint));
    });
    lettering::prepare(data, enc);
    if (fx::attached(data))
        data = media::bake_export(std::move(data), media::DeliveryKind::Drawing, enc, stop);
    std::set<std::size_t> text_layers;
    for (auto& l : data.layers)
        if (l.family == lettering::normal || l.family == lettering::indication) {
            text_layers.insert(std::size_t(&l - data.layers.data()));
            DocumentData one;
            one.base = data.base;
            one.layers = {l};
            auto resolved = lettering::worker_copy(one);
            if (!resolved)
                throw std::runtime_error("type.unreadable");
            l = std::move(resolved->layers.front());
            // Keep Text admission independent of Raster Normal after materialization.
        }
    RasterExportOptions opts;
    opts.whole = margins;
    opts.include = style.include;
    opts.trace_type = style.binary_raster ? 1 : 0;
    opts.trace_value = int(style.raster_level);
    if (style.vectors == VectorMode::Binary)
        opts.vector_binary_level = style.vector_level;
    auto crop = raster_export_page(data.base, opts);
    const auto [left, top] = crop.offset;
    DocumentData page;
    page.base = data.base;
    DocumentData result;
    result.base = std::move(crop.base);
    const auto w = result.base.width(), h = result.base.height();
    for (std::size_t i = 0; i < data.layers.size(); ++i) {
        poll(stop);
        auto& layer = data.layers[i];
        if (!layer.appearance.visible() || (layer.appearance.draft && !included(style, C::Draft)))
            continue;
        const auto family = layer.family;
        const bool vector = family == 0x22100000u || family == 0x24400000u;
        const bool drawing = vector || family == 0x12000200u || family == 0x14002000u;
        const bool correction = family == 0x24400000u || family == 0x14002000u;
        if (correction && !included(style, C::Modify))
            continue;
        if (!layer.common.flags[1] && !(family & 0x03000000u) && family != 0x10040000u)
            continue;
        if (layer.opaque)
            throw std::invalid_argument("finish.unrestored");
        if (drawing && !correction && style.change_main)
            recolor(layer, style.main_color);
        if (drawing && !correction && !included(style, C::Draw))
            continue;
        const bool textured = vector && std::ranges::any_of(layer.planes, [](const auto& p) { return bool(p.ink); });
        if (vector && !correction && style.vectors == VectorMode::Vector) {
            if (textured)
                throw std::invalid_argument("finish.textured_vector");
            resolve_drawing_inks(layer);
            if (style.join)
                join(data, i, style.gap_mm, stop);
            result.layers.push_back(vector_paint(data.layers.at(i), result.base, left, top, stop));
            auto details = data.layers.at(i);
            std::erase_if(details.planes, [](const auto& p) { return !p.raster; });
            if (details.planes.empty())
                continue;
            details.family = 0x14002000;
            details.current_plane = 0;
            details.specific.clear();
            page.layers = {std::move(details)};
            auto settings = opts;
            settings.include[std::size_t(C::Modify)] = true;
            auto lines = prepare_raster_export(page, settings, stop);
            result.layers.insert(result.layers.end(), std::make_move_iterator(lines.layers.begin()),
                                 std::make_move_iterator(lines.layers.end()));
            continue;
        }
        if (textured) {
            LayerCreateOptions o;
            o.family = correction ? 0x10000100 : 0x11001000;
            auto target = make_layer(result.base, o);
            page.layers = {layer};
            page.current_layer = 0;
            auto& input = page.layers.front();
            for (std::size_t n = 0; n < target.planes.size(); ++n) {
                for (std::size_t j = 0; j < input.planes.size(); ++j)
                    input.planes[j].common.flags[1] =
                        layer.planes[j].common.flags[1] &&
                        (correction || ((layer.planes[j].family & 0x10000u) != 0) == bool(n));
                auto image = material_lines(page, left, top, w, h, style.vectors == VectorMode::Binary,
                                            style.vector_level, stop);
                target.planes[n].raster = std::move(image);
                target.planes[n].pixels_changed = true;
            }
            result.layers.push_back(std::move(target));
            continue;
        }
        if (drawing && !layer.planes.empty() && layer.common.opacity >= 0 && layer.common.opacity <= 100 &&
            layer.common.resolution == data.base.dpi && std::ranges::all_of(layer.planes, [&](const Plane& p) {
                if (p.opaque)
                    return false;
                if (p.raster)
                    return line_bitmap_scale(layer, p) == 8 && (!p.common.flags[4] || (p.common.color >> 56) == 255);
                return vector && (p.family == 0x21210001 || p.family == 0x21220001);
            })) {
            result.layers.push_back(raster_lines(layer, result.base, left, top, style, sample, stop));
            continue;
        }
        if (vector)
            resolve_drawing_inks(layer);
        if (!drawing) {
            if ((family == 0x10000400 && !included(style, C::Draft)) ||
                (family == 0x10000100 && !text_layers.contains(i) && !included(style, C::RasterNormal)) ||
                (family == 0x18004000 && !included(style, C::Indicate)) ||
                (family == 0x40001000 && !included(style, C::CameraFrame)) ||
                (family == 0x10008000 && !included(style, C::Select)) ||
                ((family == 0x10040000 || family == 0x10010000) && !included(style, C::Shadow)))
                continue;
            if (family == 0x40001000 || family == 0x40020000) {
                result.layers.push_back(std::move(layer));
                continue;
            }
            if (family == 0x40000200u || family == 0x21200000u || family == 0x11001000u || family == 0x11000800u ||
                family == 0x10040000u || family == 0x10008000u) {
                auto shifted = [&](int pos, int delta) {
                    const auto value = std::int64_t(pos) - delta;
                    if (value < INT32_MIN || value > INT32_MAX)
                        throw std::invalid_argument("finish.geometry");
                    return int(value);
                };
                layer.common.x = shifted(layer.common.x, left);
                layer.common.y = shifted(layer.common.y, top);
                result.layers.push_back(std::move(layer));
                continue;
            }
        }
        auto settings = opts;
        if (text_layers.contains(i))
            settings.include[std::size_t(C::RasterNormal)] = true;
        page.layers.clear();
        page.layers.push_back(std::move(layer));
        page.current_layer = 0;
        auto staged = prepare_raster_export(page, settings, stop);
        for (auto& item : staged.layers) {
            if (item.family == 0x11000800u && drawing &&
                (vector ? style.vectors == VectorMode::Raster : !style.binary_raster)) {
                item.family = 0x11001000;
                for (auto& p : item.planes)
                    if (p.family == 0x11110002)
                        p.family = 0x11110001;
            }
            item.common.name = page.layers.front().common.name;
            result.layers.push_back(std::move(item));
        }
    }
    if (result.layers.empty())
        result = make_document(w, h, 32, result.base.dpi);
    result.current_layer = 0;
    for (std::size_t i = 0; i < result.layers.size(); ++i)
        if (result.layers[i].family & 0x01000000u) {
            result.current_layer = int(i);
            break;
        }
    for (std::size_t i = 0; i < result.layers.size(); ++i)
        result.layers[i].common.flags[2] = i == std::size_t(result.current_layer);
    result.dga = false;
    return result;
}
}  // namespace

DocumentData prepare(DocumentData data, const Style& style, bool margins, NativePreferenceEncoding enc,
                     std::stop_token stop) {
    return prepare_art(std::move(data), style, margins, enc, stop, nullptr);
}

DocumentData prepare_preview(Sample& sample, const Style& style, std::stop_token stop) {
    return prepare_art(sample.drawing, style, sample.margins, sample.encoding, stop, &sample);
}

Raster flatten(const DocumentData& output, bool white, std::stop_token stop) {
    poll(stop);
    auto image = render_retas_image_base(output, 32, false);
    if (!white)
        return image;
    // Flatten in the native BGRA tiles. Blank parts can share white backing;
    // writing per page pixel used to spend most of a long cut on empty paper.
    if (image.depth != 32 || !image.can_edit())
        throw std::runtime_error("finish.geometry");
    auto white_tile = std::make_shared<Bytes>(image.tile_bytes(), 255);
    for (int y = 0; y < image.height; y += Raster::tile_side)
        for (int x = 0; x < image.width; x += Raster::tile_side) {
            poll(stop);
            const TileCoord key{x / Raster::tile_side, y / Raster::tile_side};
            auto [it, blank] = image.tiles.try_emplace(key, white_tile);
            if (blank)
                continue;
            auto& tile = it->second;
            tile.detach();
            if (!tile || tile->size() != image.tile_bytes())
                throw std::runtime_error("finish.geometry");
            auto& bytes = *tile;
            for (std::size_t k = 0; k < bytes.size(); k += 4) {
                unsigned alpha = bytes[k + 3];
                if (alpha == 255)
                    continue;
                for (int c = 0; c < 3; ++c)
                    bytes[k + c] = 255u - ((255u - bytes[k + c]) * alpha + 127) / 255;
                bytes[k + 3] = 255;
            }
        }
    return image;
}
}  // namespace retas::studio::finish
