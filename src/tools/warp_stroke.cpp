#include "liquify_flow.hpp"
#include "warp_stroke.hpp"
#include "../canvas/planar_tile.hpp"
#include "../canvas/parallel.hpp"
#include "../canvas/selection_mix.hpp"
#include "../studio/drawing_planes.hpp"
#include "../studio/render/warp_gpu.hpp"
#include "retas/operations.hpp"
#include <chrono>
#include <cmath>
#include <algorithm>
#include <limits>

namespace retas::studio {
namespace {
constexpr int side = canvas::work_edge;
using I = std::int32_t;
using U = std::uint32_t;
using Wide = std::int64_t;
struct FieldTile {
    // Inverse sampling displacement, in 1/256 of a pixel. The third
    // plane stores the strongest coverage for clone and pixel brushes.
    canvas::Tile<I, 3, side> fields;
    Rect changed{}, touched{};
    FieldTile(int w, int h) : fields(w, h) {}
};
Rect add(Rect a, Rect b) {
    if (!a.width || !a.height)
        return b;
    if (!b.width || !b.height)
        return a;
    int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.x + a.width, b.x + b.width) - x, std::max(a.y + a.height, b.y + b.height) - y};
}
I fixed(double x) {
    const double v = std::clamp(x * 256., -2147418112., 2147418112.);
    return I(v + std::copysign(.50000001, v));
}
Pixel color(std::uint64_t c) {
    return {std::uint16_t(c), std::uint16_t(c >> 16), std::uint16_t(c >> 32), std::uint16_t(c >> 48)};
}
Pixel unpack(U p) {
    return Pixel::rgba8(p & 255, p >> 8 & 255, p >> 16 & 255, p >> 24);
}
Pixel rounded(Pixel p) {
    return Pixel::rgba8((p.r + 128) / 257, (p.g + 128) / 257, (p.b + 128) / 257, (p.a + 128) / 257);
}
struct Work {
    Rect area;
    FieldTile* tile;
    std::vector<Pixel> result;
    std::vector<SamplePoint> xy;
};
// Packed line samples use the native MSB-first bit layout. Keep the most
// recently sampled tile hot while walking an inverse-mapped row.
struct LineReader {
    const Raster& raster;
    TileCoord last{-1, -1};
    const Bytes* bytes{};
    static const Bytes* read(const Raster& r, TileCoord key) {
        const auto it = r.tiles.find(key);
        if (it == r.tiles.end())
            return nullptr;
        if (!it->second || it->second->size() != r.tile_bytes())
            throw std::invalid_argument("studioTools.unsupportedWarp");
        return it->second.get();
    }
    bool at(int x, int y) {
        constexpr auto n = Raster::tile_side;
        const TileCoord key{x / n, y / n};
        if (key != last) {
            bytes = read(raster, key);
            last = key;
        }
        return bytes && ((*bytes)[(y % n) * (n / 8) + (x % n) / 8] & (128u >> (x % 8)));
    }
};
struct LineJob {
    TileCoord key;
    Rect area;
    std::shared_ptr<Bytes> result;
};
Pixel linear(const Raster& image, int x, int y, unsigned u, unsigned v) {
    auto a = image.pixel(x, y);
    if (!u && !v)
        return a;
    const auto x1 = std::min(image.width - 1, x + 1), y1 = std::min(image.height - 1, y + 1);
    auto b = image.pixel(x1, y), c = image.pixel(x, y1), d = image.pixel(x1, y1);
    Wide wa = Wide(a.a) * (256 - u) * (256 - v), wb = Wide(b.a) * u * (256 - v), wc = Wide(c.a) * (256 - u) * v,
         wd = Wide(d.a) * u * v;
    auto sum = wa + wb + wc + wd;
    if (!sum)
        return {};
    const bool byte = image.depth == 32;
    auto component = [&](std::uint16_t Pixel::* k) {
        auto n = wa * (a.*k) + wb * (b.*k) + wc * (c.*k) + wd * (d.*k);
        const auto unit = byte ? 257 : 1;
        return std::uint16_t(((n + sum * unit / 2) / (sum * unit)) * unit);
    };
    auto alpha = byte ? ((sum + 257 * 32768) / (257 * 65536)) * 257 : (sum + 32768) / 65536;
    if (!alpha)
        return {};
    return {component(&Pixel::r), component(&Pixel::g), component(&Pixel::b), std::uint16_t(alpha)};
}
}  // namespace

struct WarpStroke::State {
    const Document& owner;
    const Raster& source;
    DocumentData display;
    ProcessSettings cfg;
    Tool tool;
    std::stop_token stop;
    Pixel paint;
    int x0, y0;
    int pitch{}, width{}, height{};
    double radius;
    SamplePoint clone{};
    ToolPoint last;
    Rect dirty;
    bool wrote{}, gpu_used{};
    std::map<TileCoord, FieldTile> tiles;
    std::vector<SamplePoint> prior;
    std::size_t deformed{};
    std::vector<U> packed, output;
    std::vector<SamplePoint> coords;
    std::weak_ptr<WarpSampler> worker_sampler;
    std::unique_ptr<WarpSampler> owned_sampler;
    std::unique_ptr<BinaryMask> traced;

    State(const Document& d, const StrokeOptions& o, VectorBrushStrokeSample press)
        : owner(d), source(*d.data.active_plane()->raster), display(d.data), cfg(o.process), tool(o.tool),
          stop(o.cancellation), paint(color(o.color)), x0(d.data.layers.at(d.data.current_layer).common.x),
          y0(d.data.layers.at(d.data.current_layer).common.y), radius(.5 * std::max(1, cfg.diameter)) {
        const auto& layer = d.data.layers.at(d.data.current_layer);
        if (!layer.appearance.lock_alpha &&
            (tool == Tool::Dot || (tool == Tool::Liquify && layer.common.resolution == d.data.base.dpi)))
            pitch = int(line_bitmap_scale(layer, *d.data.active_plane()));
        if (!source.can_edit() && !pitch)
            throw std::invalid_argument("studioTools.writable");
        width = source.width / std::max(1, pitch);
        height = source.height / std::max(1, pitch);
        last = point(press);
        if (tool == Tool::Clone) {
            if (!std::isfinite(cfg.src_x) || !std::isfinite(cfg.src_y))
                throw std::invalid_argument("studioTools.pickSource");
            clone = {fixed(cfg.src_x - press.client.x), fixed(cfg.src_y - press.client.y)};
        }
        if (tool == Tool::Liquify && cfg.dragged_only)
            traced = std::make_unique<BinaryMask>(width, height);
        if (tool != Tool::Liquify)
            dab(last);
        else if (radial_tool(cfg.output))
            append(press, true);
    }
    ToolPoint point(VectorBrushStrokeSample s) const {
        if (!std::isfinite(s.client.x) || !std::isfinite(s.client.y) || !std::isfinite(s.pressure))
            throw std::invalid_argument("brush.target");
        return {s.client.x - x0, s.client.y - y0, std::clamp(s.pressure, 0., 1.)};
    }
    bool within(int x, int y) const {
        const auto& selection = owner.region_selection;
        return (tool == Tool::Liquify && cfg.whole_canvas) || !selection.active() ||
               selection.contains_document(x + x0, y + y0);
    }
    bool dab(ToolPoint p) {
        if (stop.stop_requested())
            throw std::runtime_error("fill.cancelled");
        const bool dot = tool == Tool::Dot;
        double cx = p.x, cy = p.y;
        if (dot) {
            cx = std::floor(cx) + (cfg.diameter & 1 ? .5 : 0.);
            cy = std::floor(cy) + (cfg.diameter & 1 ? .5 : 0.);
        }
        auto edge = [](double pos, int max) { return int(std::clamp(std::ceil(pos - .5), 0., double(max))); };
        const auto l = edge(cx - radius, width), r = edge(cx + radius, width);
        const auto t = edge(cy - radius, height), b = edge(cy + radius, height);
        if (l >= r || t >= b)
            return false;
        const double soft = std::max(std::min(radius, 2.5), radius * (1. - cfg.hardness * .01));
        const double r2 = radius * radius;
        bool changed = false;
        for (int by = t / side; by <= (b - 1) / side; ++by)
            for (int bx = l / side; bx <= (r - 1) / side; ++bx) {
                int tx = bx * side, ty = by * side;
                auto& block =
                    tiles.try_emplace({bx, by}, std::min(side, width - tx), std::min(side, height - ty)).first->second;
                auto left = std::max(l, tx), right = std::min(r, tx + side), top = std::max(t, ty),
                     bottom = std::min(b, ty + side);
                bool touched = false;
                for (int y = top; y < bottom; ++y) {
                    const double py = y + .5 - cy;
                    auto* u = block.fields.row(0, y - ty);
                    auto* v = block.fields.row(1, y - ty);
                    auto* k = block.fields.row(2, y - ty);
                    for (int x = left; x < right; ++x) {
                        double px = x + .5 - cx;
                        const double d2 = px * px + py * py;
                        if ((!dot && d2 >= r2) || !within(x, y))
                            continue;
                        const auto i = x - tx;
                        auto w = dot ? 1. : std::min(1., (radius - std::sqrt(d2)) / soft);
                        {
                            const auto alpha = I(std::round(w * cfg.opacity * .01 * 65535));
                            if (alpha <= k[i])
                                continue;
                            k[i] = alpha;
                            u[i] = clone.x;
                            v[i] = clone.y;
                        }
                        touched = true;
                    }
                }
                if (touched) {
                    changed = true;
                    block.changed = add(block.changed, {left, top, right - left, bottom - top});
                    block.touched = add(block.touched, block.changed);
                }
            }
        return changed;
    }
    // Compose inverse displacement fields, never resample the color image
    // from a previous stamp. The pull map cannot leave the support disk.
    bool deform(const Deformation& step) {
        if (stop.stop_requested())
            throw std::runtime_error("fill.cancelled");
        const auto c = step.center;
        auto boundary = [](double x, int limit) { return int(std::clamp(std::ceil(x - .5), 0., double(limit))); };
        const int l = boundary(c.x - radius, width), r = boundary(c.x + radius, width);
        const int t = boundary(c.y - radius, height), b = boundary(c.y + radius, height);
        if (l >= r || t >= b)
            return false;
        struct Job {
            FieldTile* block;
            int tx, ty;
            Rect box;
            bool changed{};
        };
        std::vector<Job> jobs;
        const int pw = r - l + 2, ph = b - t + 2;
        prior.resize(std::size_t(pw) * ph);
        std::fill(prior.begin(), prior.end(), SamplePoint{});
        for (int by = t / side; by <= (b - 1) / side; ++by)
            for (int bx = l / side; bx <= (r - 1) / side; ++bx) {
                int tx = bx * side, ty = by * side;
                auto& block =
                    tiles.try_emplace({bx, by}, std::min(side, width - tx), std::min(side, height - ty)).first->second;
                int left = std::max(l, tx), right = std::min(r, tx + side), top = std::max(t, ty),
                    bottom = std::min(b, ty + side);
                jobs.push_back({&block, tx, ty, {left, top, right - left, bottom - top}});
            }
        if (deformed) {
            for (int by = std::max(0, t - 1) / side; by <= b / side; ++by)
                for (int bx = std::max(0, l - 1) / side; bx <= r / side; ++bx) {
                    auto it = tiles.find({bx, by});
                    if (it == tiles.end())
                        continue;
                    const auto& field = it->second.fields;
                    const auto tx = bx * side, ty = by * side;
                    const int left = std::max(l - 1, tx), right = std::min(r + 1, tx + field.width());
                    for (int y = std::max(t - 1, ty); y < std::min(b + 1, ty + field.height()); ++y) {
                        auto out = prior.data() + std::size_t(y - t + 1) * pw + (left - l + 1);
                        auto u = field.row(0, y - ty) + (left - tx), v = field.row(1, y - ty) + (left - tx);
                        for (int i = 0; i < right - left; ++i)
                            out[i] = {u[i], v[i]};
                    }
                }
        }
        const auto translate = step.kind == Deformation::Translation;
        const auto tx = -step.shift.x * 256., ty = -step.shift.y * 256.;
        const auto edge = radius - step.feather, core2 = edge * edge;
        const auto rr = radius * radius;
        auto signed_fixed = [](double v) { return I(v + std::copysign(.5, v)); };
        auto clamp_offset = [](Wide v) { return I(std::clamp<Wide>(v, -2147418112, 2147418112)); };
        auto sample = [&](int x, int y, I a, I d) {
            if (!deformed)
                return SamplePoint{a, d};
            const auto u = std::clamp<Wide>(Wide(x - l + 1) * 256 + a, 0, Wide(pw - 1) * 256 - 1);
            const auto v = std::clamp<Wide>(Wide(y - t + 1) * 256 + d, 0, Wide(ph - 1) * 256 - 1);
            const auto* p = prior.data() + std::size_t(v >> 8) * pw + (u >> 8);
            const auto fx = u & 255, fy = v & 255;
            auto component = [&](I SamplePoint::* field, I base) {
                Wide top = (p[0].*field) * (256 - fx) + (p[1].*field) * fx;
                Wide bottom = (p[pw].*field) * (256 - fx) + (p[pw + 1].*field) * fx;
                return clamp_offset(Wide(base) + ((top * (256 - fy) + bottom * fy + 32768) >> 16));
            };
            return SamplePoint{component(&SamplePoint::x, a), component(&SamplePoint::y, d)};
        };
        canvas::parallel_tiles(jobs.size(), cfg.parallel && !traced, stop, [&](auto i) {
            auto& job = jobs[i];
            auto& fields = job.block->fields;
            const auto box = job.box;
            for (int y = box.y; y < box.y + box.height; ++y) {
                const double py = y + .5 - c.y;
                const auto d = std::sqrt(std::max(0., rr - py * py));
                const auto x1 = std::max(box.x, boundary(c.x - d, width));
                const auto x2 = std::min(box.x + box.width, boundary(c.x + d, width));
                if (x1 >= x2)
                    continue;
                auto u = fields.row(0, y - job.ty), v = fields.row(1, y - job.ty), k = fields.row(2, y - job.ty);
                bool touched = false;
                for (int x = x1; x < x2; ++x) {
                    if (!within(x, y))
                        continue;
                    const double px = x + .5 - c.x;
                    double dist = px * px + py * py;
                    if (dist >= rr)
                        continue;
                    if (traced)
                        traced->set(x, y);
                    double gain = dist <= core2 ? 1. : step.weight(std::sqrt(dist));
                    gain = I(gain * 32768 + .5) * (1. / 32768);
                    I ax{}, ay{};
                    if (translate) {
                        ax = signed_fixed(tx * gain);
                        ay = signed_fixed(ty * gain);
                    } else if (step.kind == Deformation::Radial) {
                        ax = signed_fixed(-px * step.power * gain * 256);
                        ay = signed_fixed(-py * step.power * gain * 256);
                    } else {
                        auto angle = -step.power * gain;
                        auto cs = std::cos(angle) - 1, sn = std::sin(angle);
                        ax = signed_fixed(256 * (cs * px - sn * py));
                        ay = signed_fixed(256 * (sn * px + cs * py));
                    }
                    if (!(ax | ay))
                        continue;
                    auto mapped = sample(x, y, ax, ay);
                    const auto index = x - job.tx;
                    if (u[index] == mapped.x && v[index] == mapped.y)
                        continue;
                    u[index] = mapped.x;
                    v[index] = mapped.y;
                    k[index] = 65535;
                    touched = true;
                }
                if (touched) {
                    job.changed = true;
                    job.block->changed = add(job.block->changed, {x1, y, x2 - x1, 1});
                }
            }
            if (job.changed)
                job.block->touched = add(job.block->touched, job.block->changed);
        });
        ++deformed;
        return std::ranges::any_of(jobs, [](auto& job) { return job.changed; });
    }
    bool append(VectorBrushStrokeSample sample, bool stationary) {
        auto end = point(sample);
        auto start = last;
        last = end;
        if (tool == Tool::Liquify) {
            bool moved = false;
            for (auto& step : deformation_steps(cfg, start, end, stationary, {0, 0, width, height}))
                moved |= deform(step);
            return moved;
        }
        if (start.x == end.x && start.y == end.y)
            return false;
        double dx = end.x - start.x, dy = end.y - start.y;
        if (!std::isfinite(dx) || !std::isfinite(dy))
            throw std::invalid_argument("brush.target");
        // Clip the segment, not the packets. A fast stroke can enter and
        // leave the entire document without either packet landing on it.
        double a = 0, b = 1;
        auto clip = [&](double pos, double delta, int limit) {
            if (!delta)
                return pos >= -radius && pos <= limit + radius;
            double l = (-radius - pos) / delta, h = (limit + radius - pos) / delta;
            if (l > h)
                std::swap(l, h);
            a = std::max(a, l);
            b = std::min(b, h);
            return a <= b;
        };
        if (!clip(start.x, dx, width) || !clip(start.y, dy, height))
            return false;
        double step = tool == Tool::Dot ? 1. : std::max(.5, radius * .25);
        double distance = tool == Tool::Dot ? std::max(std::abs(dx), std::abs(dy)) : std::hypot(dx, dy);
        double count = std::ceil(distance * (b - a) / step);
        if (!std::isfinite(count) || count >= INT_MAX)
            throw std::invalid_argument("brush.target");
        auto n = std::max(1, int(count));
        bool changed = false;
        for (int i = 1; i <= n; ++i) {
            auto t = std::lerp(a, b, double(i) / n);
            ToolPoint center{std::lerp(start.x, end.x, t), std::lerp(start.y, end.y, t),
                             std::lerp(start.pressure, end.pressure, t)};
            changed |= dab(center);
        }
        return changed;
    }
    SamplePoint map(int x, int y, const FieldTile& tile) const {
        auto dx = tile.fields.row(0, y % side)[x % side], dy = tile.fields.row(1, y % side)[x % side];
        if (!cfg.anti_alias) {
            dx = I(std::round(double(dx) / 256.)) * 256;
            dy = I(std::round(double(dy) / 256.)) * 256;
        }
        return {dx, dy};
    }
    I coverage(const FieldTile& tile, int x, int y) const { return tile.fields.row(2, y % side)[x % side]; }
    Pixel evaluate(int x, int y, const FieldTile& tile) const {
        const int alpha = coverage(tile, x, y);
        if (!alpha)
            return source.pixel(x, y);
        if (tool == Tool::Dot) {
            const auto base = source.pixel(x, y);
            if (!paint.a) {
                auto p = base;
                p.a = std::uint16_t(Wide(base.a) * (65535 - alpha) / 65535);
                return p.a ? p : Pixel{};
            }
            return over(base, paint, std::uint16_t(alpha));
        }
        auto [dx, dy] = map(x, y, tile);
        auto sx = std::clamp<Wide>(Wide(x) * 256 + dx, 0, Wide(source.width - 1) * 256);
        auto sy = std::clamp<Wide>(Wide(y) * 256 + dy, 0, Wide(source.height - 1) * 256);
        int ix = int(sx / 256), iy = int(sy / 256);
        auto fu = unsigned(sx % 256), fv = unsigned(sy % 256);
        if (traced) {
            auto ok = [&](int s, int t) { return traced->test(s, t); };
            if (!ok(ix, iy) || (fu && !ok(ix + 1, iy)) || (fv && !ok(ix, iy + 1)) || (fu && fv && !ok(ix + 1, iy + 1)))
                return source.pixel(x, y);
        }
        if (tool == Tool::Clone && (sx != Wide(x) * 256 + dx || sy != Wide(y) * 256 + dy))
            return source.pixel(x, y);
        auto c = linear(source, ix, iy, fu, fv);
        return tool == Tool::Clone ? over(source.pixel(x, y), c, std::uint16_t(alpha)) : c;
    }
    bool render_gpu(std::vector<Work>& list) {
        if (tool != Tool::Liquify || !cfg.gpu || !cfg.anti_alias || traced || source.depth != 32 ||
            !WarpSampler::available())
            return false;
        int l = source.width, t = source.height, r = 0, b = 0;
        std::size_t count = 0;
        for (auto& j : list)
            count += std::size_t(j.area.width) * j.area.height;
        // Single small footprints take fewer reads than a full transfer.
        if (count < std::size_t(side) * side || count > UINT32_MAX / sizeof(SamplePoint))
            return false;
        coords.clear();
        coords.reserve(count);
        if (source.width - 1 > INT32_MAX / 256 || source.height - 1 > INT32_MAX / 256)
            return false;
        for (const auto& j : list) {
            auto box = j.area;
            for (int y = box.y; y < box.y + box.height; ++y)
                for (int x = box.x; x < box.x + box.width; ++x) {
                    auto [dx, dy] = map(x, y, *j.tile);
                    const auto u = I(std::clamp<Wide>(Wide(x) * 256 + dx, 0, Wide(source.width - 1) * 256));
                    const auto v = I(std::clamp<Wide>(Wide(y) * 256 + dy, 0, Wide(source.height - 1) * 256));
                    l = std::min(l, u / 256);
                    r = std::max(r, u / 256);
                    t = std::min(t, v / 256);
                    b = std::max(b, v / 256);
                    coords.push_back({u, v});
                }
        }
        int width = std::min(source.width, r + 2) - l, height = std::min(source.height, b + 2) - t;
        auto size = std::size_t(width) * height;
        // A sparse stroke should never upload the entire space between
        // two distant regions when four direct reads per point cost less.
        if (size > 4 * count || size > UINT32_MAX / sizeof(U))
            return false;
        for (auto& p : coords) {
            p.x -= l * 256;
            p.y -= t * 256;
        }
        packed.resize(size);
        output.resize(count);
        for (int y = 0; y < height; ++y) {
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            auto out = packed.data() + std::size_t(y) * width;
            for (int x = 0; x < width;) {
                auto row = source.read_row8(x + l, t + y);
                int n = std::min(width - x, row.count);
                if (!row.r)
                    std::fill_n(out + x, n, 0x00ffffffu);
                else
                    for (int i = 0; i < n; ++i) {
                        auto q = i * row.stride;
                        out[x + i] = U(row.r[q]) | (U(row.g[q]) << 8) | (U(row.b[q]) << 16) | (U(row.a[q]) << 24);
                    }
                x += n;
            }
        }
        auto shared = worker_sampler.lock();
        // A stand-alone stroke owns its device. The application instead
        // reuses a device for the lifetime of the image worker, never TLS.
        if (!shared && !owned_sampler)
            owned_sampler = std::make_unique<WarpSampler>(true);
        auto& executor = shared ? *shared : *owned_sampler;
        executor.sample(packed, width, height, coords, output);
        gpu_used |= executor.accelerated();
        std::size_t index = 0;
        for (auto& j : list)
            for (auto& pixel : j.result)
                pixel = unpack(output[index++]);
        return true;
    }
    SamplePoint displacement(int x, int y) const {
        x = std::clamp(x, 0, width - 1);
        y = std::clamp(y, 0, height - 1);
        const auto it = tiles.find({x / side, y / side});
        if (it == tiles.end())
            return {};
        const auto& f = it->second.fields;
        return {f.row(0, y % side)[x % side], f.row(1, y % side)[x % side]};
    }
    void paint_dots(LineJob& job, const Raster& visible) const {
        // The stamp is quantized in drawing pixels. Each covered pixel
        // expands to one pitch by pitch cell in the packed single-ink plane.
        constexpr int n = Raster::tile_side;
        const auto* before = LineReader::read(visible, job.key);
        const auto& selection = owner.region_selection;
        const auto box = job.area;
        for (int y = box.y; y < box.y + box.height; ++y) {
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            for (int x = box.x; x < box.x + box.width; ++x) {
                const auto field = tiles.find({x / side, y / side});
                if (field == tiles.end())
                    continue;
                const auto alpha = coverage(field->second, x, y);
                if (!alpha)
                    continue;
                const auto weight = selection.active() ? selection.coverage_document(x + x0, y + y0) : 255;
                constexpr Wide full = Wide(65535) * 65535;
                const auto level = (Wide(alpha) * weight * (paint.a ? paint.a : 65535) + full / 2) / full;
                const auto left = (x * pitch) % n;
                for (int j = 0; j < pitch; ++j) {
                    unsigned mask = 0;
                    for (int i = 0; i < pitch; ++i)
                        if (level > canvas::selection_rank(i, j, pitch))
                            mask |= 128u >> ((left + i) % 8);
                    const auto address = ((y * pitch + j) % n) * (n / 8) + left / 8;
                    const auto bits = job.result ? (*job.result)[address] : before ? (*before)[address] : 0u;
                    const auto updated = paint.a ? bits | mask : bits & ~mask;
                    if (bits != updated) {
                        if (!job.result)
                            job.result = before ? std::make_shared<Bytes>(*before)
                                                : std::make_shared<Bytes>(source.tile_bytes());
                        (*job.result)[address] = std::uint8_t(updated);
                    }
                }
            }
        }
    }
    void sample_lines(LineJob& job, const Raster& visible) const {
        // Keep the displacement in paper coordinates. Interpolate it at
        // each native subpixel centre, sampling the original bit only once.
        constexpr int n = Raster::tile_side;
        const auto box = job.area;
        const auto stride = box.width + 2;
        std::vector<SamplePoint> samples(std::size_t(stride) * (box.height + 2));
        int reach = 0;
        for (int y = -1; y <= box.height; ++y)
            for (int x = -1; x <= box.width; ++x) {
                auto delta = displacement(box.x + x, box.y + y);
                samples[(y + 1) * stride + x + 1] = delta;
                reach = std::max({reach, std::abs(delta.x), std::abs(delta.y)});
            }
        const auto* before = LineReader::read(visible, job.key);
        if (!before) {
            if (!reach)
                return;
            const int pad = (reach + 255) / 256;
            const int l = std::max(0, box.x - pad) * pitch / n;
            const int t = std::max(0, box.y - pad) * pitch / n;
            const int r = (std::min(width, box.x + box.width + pad) * pitch - 1) / n;
            const int b = (std::min(height, box.y + box.height + pad) * pitch - 1) / n;
            bool any = false;
            for (int col = l; col <= r && !any; ++col) {
                auto it = source.tiles.lower_bound({col, t});
                any = it != source.tiles.end() && it->first.x == col && it->first.y <= b;
            }
            if (!any)
                return;
        }
        LineReader ink{source};
        const int unit = pitch * 2;
        const int divisor = 256 * unit * unit / pitch;
        for (int y = box.y * pitch; y < (box.y + box.height) * pitch; ++y) {
            if (stop.stop_requested())
                throw std::runtime_error("fill.cancelled");
            const int py = y / pitch;
            const int fy = (y % pitch) * 2 + 1 - pitch;
            const int v = fy < 0 ? fy + unit : fy;
            const auto* row = samples.data() + (py - box.y + 1 - (fy < 0)) * stride + 1;
            for (int px = box.x; px < box.x + box.width; ++px) {
                if (!within(px, py) || (traced && !traced->test(px, py)))
                    continue;
                const auto* point = row + (px - box.x);
                const int left = px * pitch;
                const int address = (y % n) * (n / 8) + (left % n) / 8;
                auto bits = job.result ? (*job.result)[address] : before ? (*before)[address] : 0;
                const auto original = bits;
                for (int i = 0; i < pitch; ++i) {
                    const int fx = i * 2 + 1 - pitch;
                    const int u = fx < 0 ? fx + unit : fx;
                    const auto* p = point - (fx < 0);
                    auto delta = [&](I SamplePoint::* axis) {
                        const Wide a = Wide(p[0].*axis) * (unit - u) + Wide(p[1].*axis) * u;
                        const Wide b = Wide(p[stride].*axis) * (unit - u) + Wide(p[stride + 1].*axis) * u;
                        const auto value = a * (unit - v) + b * v;
                        return int((value + (value < 0 ? -divisor / 2 : divisor / 2)) / divisor);
                    };
                    const int x = left + i;
                    int sx = std::clamp(x + delta(&SamplePoint::x), 0, source.width - 1);
                    int sy = std::clamp(y + delta(&SamplePoint::y), 0, source.height - 1);
                    if (traced && !traced->test(sx / pitch, sy / pitch)) {
                        sx = x;
                        sy = y;
                    }
                    const auto mask = 128u >> (x % 8);
                    bits = ink.at(sx, sy) ? bits | mask : bits & ~mask;
                }
                if (bits == original)
                    continue;
                if (!job.result)
                    job.result =
                        before ? std::make_shared<Bytes>(*before) : std::make_shared<Bytes>(source.tile_bytes());
                (*job.result)[address] = std::uint8_t(bits);
            }
        }
    }
    std::vector<Rect> flush_lines(bool release) {
        const auto step = Raster::tile_side / pitch;
        std::map<TileCoord, Rect> affected;
        for (auto& [_, field] : tiles) {
            const auto area = traced && release ? field.touched : field.changed;
            field.changed = {};
            if (!area.width || !area.height)
                continue;
            // Adjacent samples share the field across tile boundaries.
            const int l = std::max(0, area.x - 1), r = std::min(width, area.x + area.width + 1);
            const int t = std::max(0, area.y - 1), b = std::min(height, area.y + area.height + 1);
            for (int y = t / step; y <= (b - 1) / step; ++y)
                for (int x = l / step; x <= (r - 1) / step; ++x) {
                    auto& box = affected[{x, y}];
                    const int x0 = std::max(l, x * step), y0 = std::max(t, y * step);
                    box = add(box, {x0, y0, std::min(r, x * step + step) - x0, std::min(b, y * step + step) - y0});
                }
        }
        std::vector<LineJob> jobs;
        jobs.reserve(affected.size());
        for (auto [key, area] : affected)
            jobs.push_back({key, area, {}});
        auto& raster = *display.active_plane()->raster;
        canvas::parallel_tiles(jobs.size(), cfg.parallel, stop, [&](auto i) {
            if (tool == Tool::Dot)
                paint_dots(jobs[i], raster);
            else
                sample_lines(jobs[i], raster);
        });
        std::vector<Rect> fresh;
        for (auto& job : jobs) {
            if (!job.result)
                continue;
            if (std::ranges::any_of(*job.result, [](auto byte) { return byte != 0; }))
                raster.tiles[job.key] = std::move(job.result);
            else
                raster.tiles.erase(job.key);
            fresh.push_back(job.area);
            dirty = add(dirty, job.area);
            wrote = true;
        }
        return fresh;
    }
    std::vector<Rect> flush(bool release) {
        if (pitch)
            return flush_lines(release);
        std::vector<Work> work;
        for (auto& [_, tile] : tiles) {
            auto box = traced && release ? tile.touched : tile.changed;
            if (!box.width || !box.height)
                continue;
            work.push_back({box, &tile, std::vector<Pixel>(std::size_t(box.width) * box.height)});
            tile.changed = {};
        }
        if (work.empty())
            return {};
        auto worker = worker_sampler.lock();
        const bool time_path = tool == Tool::Liquify && cfg.gpu && cfg.anti_alias && !traced && source.depth == 32 &&
                               worker && WarpSampler::available();
        std::size_t count = 0;
        if (time_path)
            for (const auto& item : work)
                count += item.result.size();
        const auto start = std::chrono::steady_clock::now();
        const bool graphics = (!time_path || worker->prefer_device(count, cfg.automatic)) && render_gpu(work);
        if (!graphics)
            canvas::parallel_tiles(work.size(), cfg.parallel, stop, [&](auto index) {
                auto& job = work[index];
                auto box = job.area;
                auto* out = job.result.data();
                for (int y = box.y; y < box.y + box.height; ++y) {
                    if (stop.stop_requested())
                        return;
                    for (int x = box.x; x < box.x + box.width; ++x) {
                        auto p = evaluate(x, y, *job.tile);
                        *out++ = source.depth == 32 ? rounded(p) : p;
                    }
                }
            });
        if (time_path && count >= std::size_t(side) * side)
            worker->measured(
                count, graphics && worker->accelerated(),
                std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count());
        // Merge only after the readers joined. Independent 128-pixel jobs
        // may share one 256-pixel native COW owner.
        auto& raster = *display.active_plane()->raster;
        std::vector<Rect> fresh;
        for (auto& j : work) {
            const auto b = j.area;
            auto* pixels = j.result.data();
            bool change = false;
            for (int y = b.y; y < b.y + b.height; ++y) {
                if (stop.stop_requested())
                    throw std::runtime_error("fill.cancelled");
                if (display.layers.at(display.current_layer).appearance.lock_alpha) {
                    for (int k = 0; k < b.width; ++k) {
                        const auto before = source.pixel(b.x + k, y);
                        if (!before.a || !pixels[k].a)
                            pixels[k] = before;
                        else
                            pixels[k].a = before.a;
                    }
                }
                if (raster.depth == 32) {
                    int l = 0, r = b.width;
                    {
                        auto row = raster.read_row8(b.x, y);
                        while (l < r && pixels[l] == row.at(l))
                            ++l;
                        while (r > l && pixels[r - 1] == row.at(r - 1))
                            --r;
                    }
                    if (l < r) {
                        auto row = raster.writable_row8(b.x + l, y);
                        for (int i = l; i < r; ++i) {
                            auto p = pixels[i];
                            int k = i - l;
                            row.r[k] = p.r >> 8;
                            row.g[k] = p.g >> 8;
                            row.b[k] = p.b >> 8;
                            row.a[k] = p.a >> 8;
                        }
                        change = true;
                    }
                } else
                    for (int i = 0; i < b.width; ++i) {
                        if (raster.pixel(b.x + i, y) == pixels[i])
                            continue;
                        raster.set_pixel(b.x + i, y, pixels[i]);
                        change = true;
                    }
                pixels += b.width;
            }
            if (change) {
                fresh.push_back(b);
                dirty = add(dirty, b);
                wrote = true;
            }
        }
        return fresh;
    }
};
WarpStroke::WarpStroke(const Document& d, const StrokeOptions& o, VectorBrushStrokeSample press,
                       std::weak_ptr<WarpSampler> sampler) {
    auto plane = d.data.active_plane();
    if (!plane || !plane->raster)
        throw std::invalid_argument("studioTools.writable");
    s_ = std::make_unique<State>(d, o, press);
    s_->worker_sampler = std::move(sampler);
}
WarpStroke::~WarpStroke() = default;
bool WarpStroke::append(VectorBrushStrokeSample p, bool stationary) {
    return s_->append(p, stationary);
}
std::vector<Rect> WarpStroke::flush(bool release) {
    return s_->flush(release);
}
const DocumentData& WarpStroke::data() const {
    return s_->display;
}
Rect WarpStroke::damage() const {
    return s_->dirty;
}
bool WarpStroke::accelerated() const {
    return s_->gpu_used;
}
bool WarpStroke::commit(Document& doc) {
    if (&doc != &s_->owner || s_->stop.stop_requested() || !s_->wrote)
        return false;
    const auto& plane = *s_->display.active_plane();
    const auto name = s_->tool == Tool::Liquify ? "@studioTools.liquify"
                      : s_->tool == Tool::Dot   ? "@studioTools.dot"
                                                : "@studioTools.clone";
    doc.transact(
        name,
        [&](DocumentData& d) {
            auto& p = *d.active_plane();
            p.raster = plane.raster;
            p.ink.reset();
            p.pixels_changed = true;
            if (s_->pitch)
                p.raster_modified = true;
        },
        HistorySelection::PreserveCurrent);
    return true;
}
}  // namespace retas::studio
