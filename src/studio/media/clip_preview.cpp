#include "clip_source.hpp"
#include "clip_effects.hpp"
#include "../../canvas/parallel.hpp"
#include "../render/stage_window.hpp"
#include "retas/brush/engine.hpp"
#include "retas/light_table.hpp"
#include <algorithm>
#include <memory>
#include <set>
#include <vector>
#include <utility>

namespace retas::studio::media::clip_detail {
namespace {
constexpr unsigned edge = 256, plane = edge * edge;
using Color = std::array<std::uint8_t, 4>;
using Tile = std::unique_ptr<Color[]>;

Color mix(Color base, const Color& top, unsigned mode, bool clipped) {
    if (!top[3] || (clipped && !base[3]))
        return base;
    if (!base[3])
        return top;
    const auto alpha = base[3];
    if (clipped)
        base[3] = 255;
    if (!mode) {
        over(base.data(), top.data(), top[3]);
    } else {
        const auto pixel = [](Color c) { return Pixel::rgba8(c[0], c[1], c[2], c[3]); };
        const auto v = brush::composite(pixel(base), pixel(top), brush::Composite(mode), 32768, 32768);
        base = {std::uint8_t(v.r >> 8), std::uint8_t(v.g >> 8), std::uint8_t(v.b >> 8), std::uint8_t(v.a >> 8)};
    }
    if (clipped)
        base[3] = alpha;
    return base;
}

// Retain a single color for missing tiles. A large sheet of paper and an
// empty mask take no pixel storage until a painted block changes them.
class Surface {
    unsigned width_, height_, columns_;
    std::vector<Tile> tiles_;
    Tile& tile(unsigned x, unsigned y) { return tiles_[std::size_t(y / edge) * columns_ + x / edge]; }
    Color* edit(Tile& tile) {
        if (!tile) {
            tile = std::make_unique_for_overwrite<Color[]>(plane);
            std::fill_n(tile.get(), plane, initial);
        }
        return tile.get();
    }

public:
    Color initial{};
    Surface(unsigned w, unsigned h)
        : width_(w), height_(h), columns_((w + edge - 1) / edge),
          tiles_(std::size_t(columns_) * ((h + edge - 1) / edge)) {}
    explicit Surface(const ReaderState& page) : Surface(page.w, page.h) {}
    Surface projected(unsigned w, unsigned h, const StageSample& sample) && {
        if (width_ == w && height_ == h && sample.neutral())
            return std::move(*this);
        supports(std::uint64_t(w) * h <= max_canvas_pixels);
        Surface result(w, h);
        if (!initial[3] && std::ranges::none_of(tiles_, [](const auto& t) { return bool(t); }))
            return result;
        // Project the four gate corners back onto the source. Include the
        // cubic support and a rounding guard before intersecting sparse tiles.
        const auto& m = sample.inverse;
        auto span = [&](unsigned index, unsigned limit) {
            const double x = m[index] * w, y = m[index + 1] * h, origin = m[index + 2];
            const double low = origin + std::min(0., x) + std::min(0., y);
            const double high = origin + std::max(0., x) + std::max(0., y);
            return std::pair{unsigned(std::clamp(std::floor(low) - 3, 0., double(limit))),
                             unsigned(std::clamp(std::ceil(high) + 3, 0., double(limit)))};
        };
        auto [left, right] = span(0, width_);
        auto [top, bottom] = span(3, height_);
        if (left >= right || top >= bottom || !sample.opacity)
            return result;
        if (!initial[3]) {
            unsigned x0 = right, y0 = bottom, x1 = left, y1 = top;
            for (unsigned y = top / edge * edge; y < bottom; y += edge)
                for (unsigned x = left / edge * edge; x < right; x += edge)
                    if (tile(x, y)) {
                        x0 = std::min(x0, x);
                        y0 = std::min(y0, y);
                        x1 = std::max(x1, x + edge);
                        y1 = std::max(y1, y + edge);
                    }
            if (x0 >= x1 || y0 >= y1)
                return result;
            left = std::max(left, x0);
            top = std::max(top, y0);
            right = std::min(right, x1);
            bottom = std::min(bottom, y1);
        }
        const unsigned sw = right - left, sh = bottom - top;
        auto pixel = [](const Color& c) {
            return c[3] == 255 ? PreviewPixel{c[0], c[1], c[2], 255}
                   : c[3]      ? preview_behind({}, {c[0], c[1], c[2], c[3]})
                               : PreviewPixel{};
        };
        std::vector<PreviewPixel> input(std::size_t(sw) * sh, pixel(initial));
        bool painted = initial[3] != 0;
        for (unsigned y = top; y < bottom; ++y)
            for (unsigned x = left; x < right;) {
                const auto end = std::min(right, x + edge - x % edge);
                if (auto& row = tile(x, y)) {
                    auto* p = row.get() + (y % edge) * edge + x % edge;
                    auto* out = input.data() + std::size_t(y - top) * sw + (x - left);
                    for (; x < end; ++x, ++p, ++out) {
                        painted |= (*p)[3] != 0;
                        *out = pixel(*p);
                    }
                } else
                    x = end;
            }
        tiles_.clear();
        if (!painted)
            return result;
        std::vector<PreviewPixel> output(std::size_t(w) * h);
        resample_exposure_window(input, int(sw), int(sh), int(left), int(top), output, int(w), int(h), sample);
        for (unsigned y = 0; y < h; ++y)
            for (unsigned x = 0; x < w; ++x) {
                auto c = output[std::size_t(y) * w + x];
                if (!c.a)
                    continue;
                c = light_table_straight(c);
                result.edit(result.tile(x, y))[(y % edge) * edge + x % edge] = {c.r, c.g, c.b, c.a};
            }
        return result;
    }
    void load(ReaderState& page, const Raster& grid, Id x, Id y) {
        initial = grid.initial;
        page.blocks(grid, [&](Id left, Id top, const Bytes& bytes) {
            const auto dx = left + x, dy = top + y;
            const auto first_x = std::max<Id>(0, -dx), first_y = std::max<Id>(0, -dy);
            const auto last_x = std::min<Id>({edge, Id(grid.width) - left, Id(page.w) - dx});
            const auto last_y = std::min<Id>({edge, Id(grid.height) - top, Id(page.h) - dy});
            if (first_x >= last_x || first_y >= last_y)
                return;
            for (Id j = first_y; j < last_y; ++j) {
                unsigned py = unsigned(j + dy);
                for (Id i = first_x; i < last_x;) {
                    unsigned px = unsigned(i + dx);
                    auto* dest = edit(tile(px, py)) + (py % edge) * edge + px % edge;
                    auto end = std::min<Id>(last_x, i + edge - px % edge);
                    for (; i < end; ++i, ++dest) {
                        const auto n = std::size_t(j * edge + i);
                        if (grid.channels == 1) {
                            (*dest)[3] = bytes[n];
                        } else {
                            const auto* p = bytes.data() + plane + 4 * n;
                            *dest = {p[2], p[1], p[0], bytes[n]};
                        }
                    }
                }
            }
        });
    }
    void load(const spiderui::Image& image) {
        for (unsigned y = 0; y < image.height; ++y) {
            const auto* p = image.rgba.data() + std::size_t(y) * image.width * 4;
            for (unsigned x = 0; x < image.width; ++x, p += 4)
                if (p[3])
                    edit(tile(x, y))[(y % edge) * edge + x % edge] = {p[0], p[1], p[2], p[3]};
        }
    }
    void fill(const ClipLayout::Fill& recipe, double dpi) {
        retas::Raster painted(int(width_), int(height_), 32, dpi);
        project_fill(recipe, painted);
        for (unsigned y = 0; y < height_; ++y)
            for (unsigned x = 0; x < width_;) {
                auto row = painted.read_row8(int(x), int(y));
                for (int j = 0; j < row.count; ++j, ++x) {
                    auto p = row.at(j);
                    if (p.a)
                        edit(tile(x, y))[(y % edge) * edge + x % edge] = {
                            std::uint8_t(p.r >> 8), std::uint8_t(p.g >> 8), std::uint8_t(p.b >> 8),
                            std::uint8_t(p.a >> 8)};
                }
            }
    }
    void filtered(ReaderState& page, const Layer& node, StageSample pose = {}) {
        if (!node.effects.active())
            return;
        // Extract once, releasing tile storage as rows are gathered. The
        // adjustment's coverage interpolates both alpha and premultiplied ink.
        auto source = image();
        initial = {};
        fx::Grid grid{int(width_), int(height_), 1, page.dpi};
        std::vector<fx::Word> input(grid.count()), result(grid.count());
        std::memcpy(input.data(), source->rgba.data(), source->rgba.size());
        source.reset();
        fx::Host host;
        host.run(grid, node.effects, input, result);
        const bool correction = node.effects.adjustment;
        Surface mask(width_, height_);
        mask.initial[3] = 255;
        if (correction && node.use_mask) {
            Surface native(page);
            native.load(page, page.raster(node.mask, false, true, true), node.mask_x, node.mask_y);
            pose.opacity = 1;
            mask = std::move(native).projected(width_, height_, pose);
        }
        canvas::parallel_tiles(tiles_.size(), tiles_.size() > 1, {}, [&](auto i) {
            const unsigned left = (i % columns_) * edge, top = (i / columns_) * edge;
            const auto rows = std::min(edge, height_ - top), cols = std::min(edge, width_ - left);
            const auto* masks = mask.tiles_[i].get();
            Color* dest = nullptr;
            for (unsigned y = 0; y < rows; ++y)
                for (unsigned x = 0; x < cols; ++x) {
                    auto pos = std::size_t(top + y) * width_ + left + x;
                    auto packed = result[pos];
                    auto at = y * edge + x;
                    if (correction && (node.opacity < 256 || masks || mask.initial[3] != 255)) {
                        const unsigned weight = (masks ? masks[at][3] : mask.initial[3]) * node.opacity;
                        auto src = input[pos];
                        const unsigned a = (src >> 24) * (255 * 256 - weight), b = (packed >> 24) * weight;
                        if (!a && !b)
                            continue;
                        auto mix = [&](unsigned k) {
                            return unsigned((std::uint64_t((src >> k) & 255) * a +
                                             std::uint64_t((packed >> k) & 255) * b + (a + b) / 2) /
                                            (a + b));
                        };
                        packed = mix(0) | (mix(8) << 8) | (mix(16) << 16) | (((a + b + 32640) / (255 * 256)) << 24);
                    }
                    if (!(packed >> 24))
                        continue;
                    if (!dest)
                        dest = edit(tiles_[i]);
                    std::memcpy(&dest[at], &packed, 4);
                }
        });
    }
    void apply(ReaderState& page, const Layer& node, StageSample mask_pose = {}) {
        if (!node.use_mask && node.opacity == 256)
            return;
        Surface mask(page);
        mask.initial[3] = 255;
        if (node.use_mask) {
            mask.load(page, page.raster(node.mask, false, true, true), node.mask_x, node.mask_y);
            mask_pose.opacity = 1;
            mask = std::move(mask).projected(width_, height_, mask_pose);
        } else if (mask.width_ != width_ || mask.height_ != height_) {
            mask = Surface(width_, height_);
            mask.initial[3] = 255;
        }
        auto apply_alpha = [&](Color& color, const Color& coverage) {
            color[3] = std::uint8_t((unsigned(color[3]) * coverage[3] * node.opacity + 32640) / (255 * 256));
        };
        for (std::size_t i = 0; i < tiles_.size(); ++i) {
            auto& dest = tiles_[i];
            auto& src = mask.tiles_[i];
            if (!dest && (!src || !initial[3]))
                continue;
            auto* p = edit(dest);
            for (unsigned j = 0; j < plane; ++j)
                apply_alpha(p[j], src ? src[j] : mask.initial);
        }
        apply_alpha(initial, mask.initial);
    }
    void paint(Surface top, unsigned mode, bool clipped) {
        supports((mode <= 26 || mode == 36) && width_ == top.width_ && height_ == top.height_);
        for (std::size_t i = 0; i < tiles_.size(); ++i) {
            auto& dest = tiles_[i];
            auto& src = top.tiles_[i];
            if ((!src && (!dest || !top.initial[3])) || (clipped && !dest && !initial[3]))
                continue;
            if (!dest && !initial[3]) {
                dest = std::move(src);
                continue;
            }
            auto* p = edit(dest);
            for (unsigned j = 0; j < plane; ++j)
                p[j] = mix(p[j], src ? src[j] : top.initial, mode, clipped);
        }
        initial = mix(initial, top.initial, mode, clipped);
    }
    spiderui::Picture image() {
        auto image = std::make_shared<spiderui::Image>(width_, height_);
        image->color_space = 1;
        for (unsigned top = 0; top < height_; top += edge)
            for (unsigned left = 0; left < width_; left += edge) {
                auto& src = tile(left, top);
                if (!src && !initial[3])
                    continue;
                const auto width = std::min(edge, width_ - left);
                for (unsigned j = 0; j < edge && top + j < height_; ++j) {
                    auto* p = image->rgba.data() + (std::size_t(top + j) * width_ + left) * 4;
                    if (src) {
                        std::memcpy(p, src.get() + j * edge, 4 * width);
                    } else {
                        for (unsigned i = 0; i < width; ++i)
                            std::memcpy(p + i * 4, initial.data(), 4);
                    }
                }
                src.reset();
            }
        return image;
    }
};

struct Preview {
    ReaderState& page;
    std::set<Id> visited;
    const TimelineStage* tree{};
    double frame{};
    bool apply_camera{};
    unsigned width{}, height{};
    std::map<Id, const StageNode*> locations;
    explicit Preview(ReaderState& src, const TimelineStage* stage, double f, bool through_camera)
        : page(src), tree(stage && stage->animated() ? stage : nullptr), frame(f), apply_camera(through_camera),
          width(src.w), height(src.h) {
        if (tree) {
            auto gate = apply_camera ? tree->size(int(width), int(height)) : std::array{int(width), int(height)};
            width = unsigned(gate[0]);
            height = unsigned(gate[1]);
            supports(std::uint64_t(width) * height <= max_canvas_pixels);
            for (auto& node : tree->nodes)
                locations.emplace(node.source, &node);
        }
    }
    Surface render(Id id, unsigned depth = 0) {
        check(depth < 128 && visited.insert(id).second);
        const auto& node = page.nodes.at(id);
        auto item = locations.find(id);
        const auto* stage = item == locations.end() ? nullptr : item->second;
        const bool composed = tree && (id == page.root || id == page.paper_id || (stage && stage->group()));
        Surface out(composed ? width : page.w, composed ? height : page.h);
        if ((!node.visible && depth) || node.auxiliary() || !node.opacity)
            return tree && stage ? Surface(width, height) : std::move(out);
        if (node.animation) {
            if (auto at = page.exposed.find(id); at != page.exposed.end() && at->second)
                out = render(at->second, depth + 1);
        } else if (node.first) {
            // LayerFirstChildIndex is the bottom. Resolve each clipping
            // stack against its own base before adding it to the folder.
            for (auto child = node.first; child;) {
                const auto& base = page.nodes.at(child);
                if (base.effects.adjustment) {
                    check(visited.insert(child).second);
                    if (base.visible && base.opacity)
                        out.filtered(page, base);
                    child = base.next;
                    continue;
                }
                auto part = render(child, depth + 1);
                child = base.next;
                while (child && page.nodes.at(child).clipped) {
                    const auto& layer = page.nodes.at(child);
                    if (base.visible && base.opacity && layer.visible && layer.opacity) {
                        if (layer.effects.adjustment) {
                            check(visited.insert(child).second);
                            part.filtered(page, layer);
                        } else
                            part.paint(render(child, depth + 1), layer.effects.texture() ? 14 : layer.mode, true);
                    }
                    child = layer.next;
                }
                if (base.visible && base.opacity && !base.auxiliary())
                    out.paint(std::move(part), base.effects.texture() ? 14 : base.mode, false);
            }
        } else if (node.type == 1584) {
            out.initial = {node.color[0], node.color[1], node.color[2], 255};
        } else if (node.vector && node.stroke) {
            try {
                out.load(*vector_preview(page, id));
            } catch (const Unsupported&) {
                out.load(page, page.raster(node.raster), node.x, node.y);
            }
        } else if (node.embedded) {
            page.output = std::make_shared<spiderui::Image>(page.w, page.h);
            try {
                page.stored(node, 256);
                out.load(*page.output);
            } catch (const Unsupported&) {
                if (!node.raster)
                    throw;
                out.load(page, page.raster(node.raster, false, true), node.x, node.y);
            }
            page.output.reset();
        } else if (node.raster && !node.folder) {
            auto grid = page.raster(node.raster, false, true);
            if (node.fill && !grid.initial[3] && !grid.extent.size)
                out.fill(*node.fill, page.dpi);
            else
                out.load(page, grid, node.x, node.y);
        } else if (node.fill && !node.folder)
            out.fill(*node.fill, page.dpi);
        StageSample pose;
        if (tree && stage)
            pose = tree->sample(stage, frame, int(page.w), int(page.h), apply_camera);
        if (!node.effects.adjustment)
            out.filtered(page, node);
        out.apply(page, node, composed ? pose : StageSample{});
        if (tree && stage && !composed)
            return std::move(out).projected(width, height, pose);
        return out;
    }
};
}  // namespace

spiderui::Picture native_preview(ReaderState& source, Id owner, const TimelineStage* stage, double frame,
                                 bool apply_camera) {
    supports(source.nodes.contains(owner));
    return Preview(source, stage, frame, apply_camera).render(owner).image();
}
}  // namespace retas::studio::media::clip_detail
