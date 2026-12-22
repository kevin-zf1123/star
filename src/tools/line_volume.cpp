#include "retas/capacity.hpp"
#include "../vector/vector_native_mask_scope.hpp"
#include "retas/line_volume.hpp"
#include "../vector/vector_tool_output_admission.hpp"
#include "../canvas/raster/native_offscreen.hpp"
#include "retas/numeric.hpp"
#include "retas/vector_color_metadata.hpp"
#include "retas/vector_face_archive.hpp"
#include "retas/vector_extension_archive.hpp"
#include "../document/vector_document_geometry.hpp"
#include "../vector/edit/vector_graph_edit.hpp"
#include "../document/vector_draw_history.hpp"
#include "vector/stylos_filter_range.hpp"
#include "../vector/geometry/vector_temporary_coordinates.hpp"
#include "../vector/geometry/vector_probe.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

namespace retas {
namespace {
struct Area {
    int left{}, top{}, right{}, bottom{};
    bool empty() const { return left >= right || top >= bottom; }
};
Area clip(Rect r, const Raster& image) {
    return {int(std::clamp<std::int64_t>(r.x, 0, image.width)), int(std::clamp<std::int64_t>(r.y, 0, image.height)),
            int(std::clamp<std::int64_t>(std::int64_t(r.x) + r.width, 0, image.width)),
            int(std::clamp<std::int64_t>(std::int64_t(r.y) + r.height, 0, image.height))};
}
bool transparent(Pixel p, bool white) {
    return !p.a || (white && p.r == 65535 && p.g == 65535 && p.b == 65535);
}
struct Cancelled {};
void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw Cancelled{};
}
bool present(const Raster& image, int x, int y) {
    return image.tiles.contains({x / 256, y / 256});
}
Pixel native_color(const Raster& image, int x, int y) {
    return present(image, x, y) ? raster_stroke_surface_pixel(image, x, y) : Pixel{0, 0, 0, 0};
}
void store_native(Raster& image, int x, int y, Pixel color) {
    if (image.can_edit())
        image.set_pixel(x, y, color);
    else
        offscreen_detail::store_color(image, x, y, color);
}
template <class Function> void blocks(Area area, Function function) {
    for (int ty = area.top / 256; ty <= (area.bottom - 1) / 256; ++ty)
        for (int tx = area.left / 256; tx <= (area.right - 1) / 256; ++tx)
            function(TileCoord{tx, ty},
                     Area{std::max(area.left, tx * 256), std::max(area.top, ty * 256),
                          std::min(area.right, (tx + 1) * 256), std::min(area.bottom, (ty + 1) * 256)});
}
void validate(const Raster& image) {
    if (!raster_stroke_surface_supported(image) || image.width <= 0 || image.height <= 0 ||
        image.width > retas::capacity::extent || image.height > retas::capacity::extent ||
        std::uint64_t(image.width) * image.height > retas::capacity::pixels || !std::isfinite(image.resolution) ||
        image.resolution <= 0)
        throw std::invalid_argument("线宽目标图像无效。");
    for (const auto& [key, bytes] : image.tiles)
        if (key.x < 0 || key.y < 0 || key.x > (image.width - 1) / 256 || key.y > (image.height - 1) / 256 || !bytes ||
            bytes->size() != image.tile_bytes())
            throw std::invalid_argument("线宽目标的图块数据无效。");
}
// Native 32-bit Copy(flag1) aliases full blocks (including an absent block),
// but fills a partial absent source rectangle with the destination clear
// color. Copy64 writes every ROI pixel and materializes absent regions white.
void copy_area(const Raster& source, Raster& destination, Area area, std::stop_token stop) {
    blocks(area, [&](TileCoord tile, Area part) {
        poll(stop);
        const auto found = source.tiles.find(tile);
        if (source.depth == 32 && part.left == tile.x * 256 && part.top == tile.y * 256 &&
            part.right == part.left + 256 && part.bottom == part.top + 256) {
            if (found == source.tiles.end())
                destination.tiles.erase(tile);
            else
                destination.tiles[tile] = found->second;
            return;
        }
        for (int y = part.top; y < part.bottom; ++y)
            for (int x = part.left; x < part.right; ++x)
                store_native(destination, x, y, found == source.tiles.end() ? Pixel{} : native_color(source, x, y));
    });
}
Raster expand(const Raster& source, int radius, Area area, bool white, std::stop_token stop) {
    Raster result(source.width, source.height, source.depth, source.resolution),
        scratch(source.width, source.height, source.depth, source.resolution);
    copy_area(source, result, area, stop);
    Raster* current = &result;
    Raster* next = &scratch;
    constexpr std::array<std::array<int, 2>, 4> neighbors{{{-1, 0}, {1, 0}, {0, -1}, {0, 1}}};
    for (int pass = 0; pass < radius; ++pass) {
        // GetBlockArea is tile-Y, tile-X, then row-Y and pixel-X. Last writer
        // wins on a new transparent pixel reached by multiple source colors.
        blocks(area, [&](TileCoord tile, Area part) {
            poll(stop);
            if (!current->tiles.contains(tile))
                return;
            for (int y = part.top; y < part.bottom; ++y)
                for (int x = part.left; x < part.right; ++x) {
                    const auto p = current->pixel(x, y);
                    if (transparent(p, white))
                        continue;
                    store_native(*next, x, y, p);
                    for (const auto& delta : neighbors) {
                        const int xx = x + delta[0], yy = y + delta[1];
                        if (current->contains(xx, yy) && transparent(native_color(*current, xx, yy), white))
                            store_native(*next, xx, yy, p);
                    }
                }
        });
        std::swap(current, next);  // Deliberately retain the other buffer's data.
    }
    if (current != &result)
        copy_area(*current, result, area, stop);
    return result;
}
Raster contract(const Raster& source, int radius, Area area, bool white, std::stop_token stop) {
    auto vertical = source;
    for (int x = area.left; x < area.right; ++x) {
        poll(stop);
        bool occupied = !transparent(native_color(source, x, area.top), false);
        for (int y = area.top; y < area.bottom; ++y) {
            const bool next = !transparent(native_color(source, x, y), white);
            if (occupied && !next)
                for (int yy = std::max(area.top, y - radius); yy < y; ++yy)
                    store_native(vertical, x, yy, {});
            else if (!occupied && next)
                for (int yy = y; yy < std::min<std::int64_t>(area.bottom, std::int64_t(y) + radius); ++yy)
                    store_native(vertical, x, yy, {});
            occupied = next;
        }
    }
    auto horizontal = vertical;
    for (int y = area.top; y < area.bottom; ++y) {
        poll(stop);
        bool occupied = !transparent(native_color(vertical, area.left, y), white);
        for (int x = area.left; x < area.right; ++x) {
            const bool next = !transparent(native_color(vertical, x, y), white);
            if (occupied && !next)
                for (int xx = std::max(area.left, x - radius); xx < x; ++xx)
                    store_native(horizontal, xx, y, {});
            else if (!occupied && next)
                for (int xx = x; xx < std::min<std::int64_t>(area.right, std::int64_t(x) + radius); ++xx)
                    store_native(horizontal, xx, y, {});
            occupied = next;
        }
    }
    return horizontal;
}
bool supported(const Plane& plane) {
    return !plane.opaque && plane.raster && raster_stroke_surface_supported(*plane.raster) &&
           (plane.family & 0xf0000000u) == 0x10000000u && std::isfinite(plane.common.resolution) &&
           plane.common.resolution > 0 && plane.raster->resolution == plane.common.resolution;
}
Raster expand_bits(const Raster& source, int radius, Area area, std::stop_token stop) {
    auto vertical = source;
    for (int y = area.top; y < area.bottom; ++y) {
        poll(stop);
        for (int x = area.left; x < area.right; ++x) {
            if (!selection_detail::raw_pixel(source, x, y))
                continue;
            for (int yy = std::max(area.top, y - radius); yy < std::min(area.bottom, y + radius + 1); ++yy)
                selection_detail::store_raw_pixel(vertical, x, yy, 1);
        }
    }
    auto horizontal = vertical;
    for (int y = area.top; y < area.bottom; ++y) {
        poll(stop);
        for (int x = area.left; x < area.right; ++x) {
            if (!selection_detail::raw_pixel(vertical, x, y))
                continue;
            for (int xx = std::max(area.left, x - radius); xx < std::min(area.right, x + radius + 1); ++xx)
                selection_detail::store_raw_pixel(horizontal, xx, y, 1);
        }
    }
    return horizontal;
}
bool selected(const Plane& plane, bool batch = false) {
    return plane.common.flags[1] && (batch || plane.common.flags[2]) && !plane.common.flags[0];
}
bool vector_owner(const Layer& l, bool batch = false) {
    return (batch && l.family == 0x40002000u) || l.family == 0x22100000 || l.family == 0x24400000 ||
           l.family == 0x20000200 || l.family == 0x21200000 || l.family == 0x20800000;
}
bool face_plane(const Plane& p) {
    return p.family == 0x22100001 || p.family == 0x22100002;
}
bool selected_line(const Plane& p, bool batch = false) {
    return selected(p, batch) && !face_plane(p) &&
           (!batch || p.family == 0x21110001u || p.family == 0x21120001u || p.family == 0x21210001u ||
            p.family == 0x21220001u);
}
bool line_plane(const Plane& p) {
    return p.family == 0x21110001 || p.family == 0x21120001 || p.family == 0x21210001 || p.family == 0x21220001;
}
bool vector_plane(const Plane& p, double dpi) {
    return !p.opaque && !p.raster &&
           (p.family == 0x21110001 || p.family == 0x21120001 || p.family == 0x21210001 || p.family == 0x21220001) &&
           p.common.width == 0 && p.common.height == 0 && p.common.depth == 0 &&
           p.common.resolution == numeric_detail::binary64(dpi * 16);
}
void budget(std::uint64_t& n, std::uint64_t v, std::uint64_t cap, const char* message) {
    if (v > cap || n > cap - v)
        throw std::length_error(message);
    n += v;
}
float f32(double v) {
    const float f = static_cast<float>(v);
    if (!std::isfinite(f) || f < 0)
        throw std::invalid_argument("Invalid vector line width");
    return f;
}
void unite(VectorBounds& a, VectorBounds b) {
    if (b.left >= b.right || b.top >= b.bottom)
        return;
    if (a.left >= a.right || a.top >= a.bottom) {
        a = b;
        return;
    }
    a = {std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom)};
}
template <class T> auto mutable_index(std::vector<VectorPoolRecord<T>>& pool) {
    std::map<int, T*> out;
    for (auto& r : pool)
        out.emplace(r.index, &r.value);
    return out;
}
struct WidthNodes {
    std::map<int, VectorPoolRecord<VectorLineScale>> records;
    int cursor{}, high{-1};
    bool structural{};
    std::uint64_t& nodes;
    std::uint64_t& refs;
    std::uint64_t& wire;
    std::uint64_t& work;
    std::stop_token stop;
    std::uint64_t node_limit{retas::capacity::counter}, reference_limit{retas::capacity::counter};
    int lowest() {
        for (int id = 0;; ++id) {
            poll(stop);
            budget(work, 32, retas::capacity::counter, "Vector width allocator work limit");
            if (!records.contains(id))
                return id;
        }
    }
    WidthNodes(const VectorLineArchive& a, std::uint64_t& n, std::uint64_t& r, std::uint64_t& bytes, std::uint64_t& w,
               std::stop_token s, std::optional<int> previous)
        : nodes(n), refs(r), wire(bytes), work(w), stop(s) {
        for (const auto& record : a.scales) {
            records.emplace(record.index, record);
            high = std::max(high, record.index);
        }
        if (previous) {
            if (*previous < high || *previous < -1)
                throw std::invalid_argument("Invalid live vector width pool H");
            high = *previous;
        }
        cursor = lowest();
    }
    int create(float scale, float parameter) {
        budget(nodes, 1, node_limit, "Vector width record limit");
        budget(refs, 1, reference_limit, "Vector width profile reference limit");
        budget(wire, 20, retas::capacity::section, "Vector width wire limit");
        const int id = cursor;
        records.emplace(id,
                        VectorPoolRecord<VectorLineScale>{
                            id, {std::bit_cast<std::uint32_t>(scale), std::bit_cast<std::uint32_t>(parameter)}, {}});
        if (std::int64_t(cursor) == std::int64_t(high) + 1) {
            high = cursor;
            ++cursor;
        } else
            cursor = lowest();
        structural = true;
        return id;
    }
    void release(int id) {
        poll(stop);
        const auto r = records.find(id);
        if (r != records.end()) {
            wire -= 20 + r->second.suffix.size();
            records.erase(r);
            --nodes;
            --refs;
            if (cursor > id) {
                cursor = id;
                if (high == id)
                    --high;
            }
            structural = true;
        }
    }
    void publish(VectorLineArchive& a) {
        if (structural) {
            a.scales.clear();
            for (const auto& [id, r] : records) {
                (void)id;
                a.scales.push_back(r);
            }
            a.high_water[1] = high;
        } else
            for (auto& r : a.scales)
                r.value = records.at(r.index).value;
    }
};
// A local width edit uses the same native width profile as a normal
// stroke. Only mask crossings and the transition shoulders need new keys.
// Accumulate distance in drawing units across all the selected line's
// spans, including a member stored in the opposite direction.
struct WidthProbe {
    VectorSubcurve* curve{};
    int key{-1};
    float t{}, width{};
    double distance{}, weight{};
    bool inside{}, keep{};
};
void transition_width(VectorLine& line, double ramp, const vector_probe_detail::Graph& graph,
                      const vector_probe_detail::Scope& scope, WidthNodes& pool,
                      const std::map<int, VectorModelCurve*>& models, const std::map<int, VectorSubcurve*>& subs,
                      vector_probe_detail::Budget budget, StylosInputPlatform platform, auto& effective,
                      auto& transform) {
    constexpr auto probe_limit = std::size_t(1) << 20;
    auto far = [](auto a, auto b) { return std::hypot(double(a.x) - b.x, double(a.y) - b.y); };
    std::vector<WidthProbe> path;
    double distance{};
    for (auto member : line.members) {
        auto& model = *models.at(member.model);
        const auto& ids = model.subcurves;
        for (std::size_t k = 0; k < ids.size(); ++k) {
            auto& sub = *subs.at(ids[member.selector ? k : ids.size() - 1 - k]);
            const auto arc = graph.curve(model, sub, budget);
            const auto controls = effective(sub);
            // For a quadratic the maximum speed is bounded by twice
            // the longer control edge. Probe at most half a pixel apart.
            const double speed = arc.linear ? far(arc.start, arc.end)
                                            : 2. * std::max(far(arc.start, arc.control), far(arc.control, arc.end));
            const auto steps = vector_probe_detail::curve_matches(arc, scope, false, budget, platform)
                                   ? std::max(1., std::ceil(speed / 8.))
                                   : 1.;
            if (steps > probe_limit || controls.size() > probe_limit ||
                steps + controls.size() + path.size() > probe_limit)
                throw std::length_error("Vector width transition work limit");
            auto first = path.size();
            auto add = [&](int id, float t, float width) {
                auto p = vector_probe_detail::node_position(arc, t, budget, platform);
                path.push_back({&sub, id, t, width, 0, 0, scope.point(p, budget), id >= 0});
            };
            std::size_t i{};
            for (unsigned j = 0; j <= unsigned(steps); ++j) {
                const auto t = float(j / steps);
                while (i < controls.size() && controls[i].parameter <= t) {
                    const auto& v = controls[i++];
                    add(v.id, v.parameter, v.width);
                }
                if (i && controls[i - 1].parameter == t)
                    continue;
                float width = 1;
                if (!controls.empty()) {
                    if (i == 0)
                        width = controls.front().width;
                    else if (i == controls.size())
                        width = controls.back().width;
                    else {
                        const auto& a = controls[i - 1];
                        const auto& b = controls[i];
                        width = std::lerp(a.width, b.width, (t - a.parameter) / (b.parameter - a.parameter));
                    }
                }
                add(-1, t, width);
            }
            if (!member.selector)
                std::reverse(path.begin() + std::ptrdiff_t(first), path.end());
            path.at(first).keep = path.back().keep = true;
            auto previous = vector_probe_detail::position(arc, path[first].t, budget, platform);
            for (auto j = first; j < path.size(); ++j) {
                auto pos = vector_probe_detail::position(arc, path[j].t, budget, platform);
                distance += far(previous, pos);
                path[j].distance = distance;
                previous = pos;
            }
        }
    }
    // Confine both ramps to the covered interval. Even a one-pixel sweep
    // reaches the requested value at its centre. True ends need no fade.
    for (std::size_t a = 0; a < path.size();) {
        if (!path[a].inside) {
            ++a;
            continue;
        }
        auto b = a;
        while (b + 1 < path.size() && path[b + 1].inside)
            ++b;
        path[a].keep = path[b].keep = true;
        if (a)
            path[a - 1].keep = true;
        if (b + 1 < path.size())
            path[b + 1].keep = true;
        const auto span = path[b].distance - path[a].distance;
        const double width = std::min(ramp, span * (a && b + 1 < path.size() ? .5 : 1.));
        double max_weight = 0.;
        for (auto j = a; j <= b; ++j) {
            auto& pt = path[j];
            double w = 1;
            if (width > 0) {
                if (a)
                    w = std::min(w, (pt.distance - path[a].distance) / width);
                if (b + 1 < path.size())
                    w = std::min(w, (path[b].distance - pt.distance) / width);
            }
            pt.weight = w * w * (3. - 2. * w);
            max_weight = std::max(max_weight, pt.weight);
        }
        for (auto j = a; j <= b; ++j) {
            auto& pt = path[j];
            pt.weight = max_weight > 0 ? pt.weight / max_weight : 1.;
            if (j != a && pt.weight != path[j - 1].weight) {
                // Preserve both sides of a flat-topped response. Otherwise
                // interpolation cuts across the requested maximum.
                auto& last = path[j - 1];
                if (pt.weight == 1 || last.weight == 1 || std::round(pt.weight * 12) != std::round(last.weight * 12))
                    pt.keep = last.keep = true;
            }
        }
        a = b + 1;
    }
    for (std::size_t a = 0; a < path.size();) {
        auto b = a + 1;
        auto& sub = *path[a].curve;
        while (b < path.size() && path[b].curve == &sub)
            ++b;
        if (path[a].t > path[b - 1].t)
            std::reverse(path.begin() + std::ptrdiff_t(a), path.begin() + std::ptrdiff_t(b));
        bool inserted = false, changed = false;
        for (auto j = a; j < b; ++j) {
            auto& pt = path[j];
            if (pt.keep && pt.weight > 0) {
                auto target = transform(pt.width);
                auto width = f32(std::lerp(double(pt.width), double(target), pt.weight));
                changed |= pt.width != width;
                pt.width = width;
            }
            inserted |= pt.keep && pt.key < 0;
        }
        if (changed) {
            if (inserted)
                sub.scales.clear();
            for (auto j = a; j < b; ++j)
                if (auto& pt = path[j]; pt.keep) {
                    if (pt.key < 0)
                        pt.key = pool.create(pt.width, pt.t);
                    else
                        pool.records.at(pt.key).value.scale_bits = std::bit_cast<unsigned>(pt.width);
                    if (inserted)
                        sub.scales.push_back(pt.key);
                }
        }
        a = b;
    }
}
// 585DE0 rewrites effective loaded node parameters, preserving untouched raw
// endpoint words in the lossless archive. Insertion retains original gap
// boundaries and samples the live, already rounded interpolation chain.
void region_width(VectorLine& line, const LineVolumeSettings& settings, float scalar,
                  const vector_probe_detail::Graph& graph, const vector_probe_detail::Scope& scope, WidthNodes& scales,
                  const std::map<int, VectorModelCurve*>& models, const std::map<int, VectorSubcurve*>& subcurves,
                  std::uint64_t& work, std::stop_token stop, bool marked, StylosInputPlatform platform,
                  double transition) {
    using numeric_detail::binary64;
    const vector_probe_detail::Budget query{work, stop};
    const auto step = [&](double value) {
        return platform == StylosInputPlatform::MacI386 ? double(float(value)) : value;
    };
    const float base = std::bit_cast<float>(line.half_width_bits);
    float q = scalar;
    if (settings.type <= 1 || settings.type == 4) {
        if (base == 0)
            throw std::invalid_argument("Vector partial width has zero divisor base");
        q = f32(binary64(double(scalar) / base));
    }
    const auto each = [&](auto visit) {
        for (auto member : line.members) {
            poll(stop);
            auto& model = *models.at(member.model);
            query.charge(model.subcurves.size() + 1);
            for (auto id : model.subcurves)
                visit(model, *subcurves.at(id));
        }
    };
    const auto materialize = [&](VectorSubcurve& sub, float width) {
        if (sub.scales.empty())
            sub.scales = {scales.create(width, 0), scales.create(width, 1)};
    };
    if (models.at(line.members.front().model)->flags & 2)
        each([&](VectorModelCurve& model, VectorSubcurve& sub) {
            model.flags &= ~2u;
            materialize(sub, 1);
        });
    struct Node {
        int id;
        float parameter, width;
    };
    const auto effective = [&](const VectorSubcurve& sub) {
        std::vector<Node> out;
        query.charge(32 * (sub.scales.size() + 1));
        out.reserve(sub.scales.size());
        float previous = -1;
        for (std::size_t i = 0; i < sub.scales.size(); ++i) {
            const auto id = sub.scales[i];
            const auto& node = scales.records.at(id).value;
            float t = std::bit_cast<float>(node.parameter_bits);
            if (i == 0)
                t = 0;
            if (i + 1 == sub.scales.size())
                t = 1;
            const auto w = std::bit_cast<float>(node.scale_bits);
            if (!std::isfinite(t) || t < 0 || t > 1 || t < previous || !std::isfinite(w) || w < 0)
                throw std::invalid_argument("Invalid vector partial width profile");
            previous = t;
            out.push_back({id, t, w});
        }
        return out;
    };
    const auto interpolate = [&](const VectorSubcurve& sub, float t) {
        const auto nodes = effective(sub);
        if (nodes.empty())
            return 1.f;
        if (t <= 0)
            return nodes.front().width;
        if (t >= 1)
            return nodes.back().width;
        for (std::size_t i = 1; i < nodes.size(); ++i)
            if (nodes[i].parameter > t) {
                const auto& a = nodes[i - 1];
                const auto& b = nodes[i];
                const double left = step(step(double(b.parameter) - t) * a.width);
                const double right = step(step(double(t) - a.parameter) * b.width);
                return f32(step(left + right) / step(double(b.parameter) - a.parameter));
            }
        return 1.f;
    };
    float maximum{};
    auto transform = [&](float before) {
        double changed{};
        switch (settings.type) {
        case 0:
            changed = binary64(double(before) + q);
            break;
        case 1: {
            const double floor = settings.keep_core ? std::min(double(before), 8. / base) : 0.;
            changed = binary64(double(before) - q);
            // Width nodes can carry -0. Do not change a zero's sign
            // when a subtraction of zero leaves the word untouched.
            if (changed < floor)
                changed = floor;
            break;
        }
        case 2:
        case 3:
            changed = binary64(double(q) * before);
            break;
        case 4:
            changed = q;
            break;
        }
        const auto after = f32(changed);
        maximum = std::max(maximum, after);
        return after;
    };
    const auto rewrite = [&](int id) {
        query.charge(32);
        auto& bits = scales.records.at(id).value.scale_bits;
        bits = std::bit_cast<unsigned>(transform(std::bit_cast<float>(bits)));
    };
    if (!marked && settings.sampling == LineVolumeSettings::Sampling::Transition)
        transition_width(line, transition, graph, scope, scales, models, subcurves, query, platform, effective,
                         transform);
    else
        each([&](VectorModelCurve& model, VectorSubcurve& sub) {
            const auto& b = model.scalars;
            if (!vector_probe_detail::overlap({b[0], b[1], b[2], b[3]}, scope.bounds))
                return;
            if (marked) {
                if (model.flags & 0x10000)
                    for (auto node : effective(sub))
                        rewrite(node.id);
                return;
            }
            const auto curve = graph.curve(model, sub, query);
            if (!vector_probe_detail::curve_matches(curve, scope, false, query, platform))
                return;
            if (vector_probe_detail::curve_matches(curve, scope, true, query, platform)) {
                for (auto node : effective(sub))
                    rewrite(node.id);
                return;
            }
            const auto n = std::trunc(binary64(vector_probe_detail::insertion_length(curve, query, platform) / 256));
            if (!std::isfinite(n) || n < 0 || n > retas::capacity::count)
                throw std::length_error("Vector width subdivision count limit");
            if (n && settings.sampling != LineVolumeSettings::Sampling::Existing) {
                const auto original = effective(sub);
                if (original.empty())
                    throw std::invalid_argument("Vector partial insertion needs a live profile head");
                const float h = float(binary64(1 / n));
                for (std::size_t i = 1; i < original.size(); ++i) {
                    float left = original[i - 1].parameter;
                    const float right = original[i].parameter;
                    if (step(double(right) - left) <= h)
                        continue;
                    for (auto candidate = step(double(left) + h); candidate < right;
                         candidate = step(double(left) + h)) {
                        query.charge(32);
                        const float t = float(candidate);
                        if (t <= left)
                            throw std::invalid_argument("Vector partial insertion makes no parameter progress");
                        const auto width = interpolate(sub, t);
                        const auto before = std::find(sub.scales.begin(), sub.scales.end(), original[i].id);
                        if (before == sub.scales.end())
                            throw std::invalid_argument("Lost vector partial gap boundary");
                        const auto id = scales.create(width, t);
                        sub.scales.insert(before, id);
                        left = t;
                    }
                }
            }
            for (auto node : effective(sub))
                if (scope.point(vector_probe_detail::node_position(curve, node.parameter, query, platform), query))
                    rewrite(node.id);
        });
    // All five region modes share this tail. Only rewritten nodes determine
    // maximum, but normalization includes every member and ROI-outside node.
    if (maximum > 5) {
        const auto normal = f32(binary64(5.0 / maximum));
        each([&](VectorModelCurve& model, VectorSubcurve& sub) {
            model.flags &= ~2u;
            if (sub.scales.empty())
                materialize(sub, normal);
            else
                for (auto id : sub.scales) {
                    query.charge(32);
                    auto& bits = scales.records.at(id).value.scale_bits;
                    bits = std::bit_cast<std::uint32_t>(f32(binary64(double(std::bit_cast<float>(bits)) * normal)));
                }
        });
        line.half_width_bits = std::bit_cast<std::uint32_t>(f32(binary64(double(base) / normal)));
    }
}
struct DrawingWidthHistory {
    StylosInputPlatform platform{StylosInputPlatform::Win32};
    std::optional<vector_draw_history_detail::EncodedDrawing> before, after;
    std::uint64_t work{};
};
LineVolumeResult vector_width(DocumentData& data, const LineVolumeSettings& settings, bool metric,
                              const std::optional<Rect>& bounds, const BinaryMask* mask,
                              const std::optional<Rect>& writes, std::stop_token stop, LineEditCaller caller,
                              const std::optional<RasterSelection>& selection,
                              const vector_probe_detail::Scope* native_scope = nullptr, bool marked = false,
                              std::optional<bool> direct_override = {}, std::uint64_t setup_work = 0,
                              DrawingWidthHistory* history = nullptr, std::uint64_t setup_storage = 0) {
    LineVolumeResult result;
    poll(stop);
    const auto& original = data.layers.at(std::size_t(data.current_layer));
    const Rect full{0, 0, original.common.width, original.common.height};
    if (full.width <= 0 || full.height <= 0 || full.width > retas::capacity::extent ||
        full.height > retas::capacity::extent || (original.common.depth != 32 && original.common.depth != 64))
        throw std::invalid_argument("Invalid vector line width owner");
    constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter;
    std::uint64_t wire = original.specific.size(), work = setup_work, storage = setup_storage;
    for (const auto& p : original.planes)
        budget(wire, p.specific.size(), retas::capacity::section, "Vector line width wire limit");
    if (wire > retas::capacity::section)
        throw std::length_error("Vector line width wire limit");
    const bool drawing = data.dga && vector_graph_detail::drawing_owner(original);
    const auto platform = drawing && history ? history->platform : StylosInputPlatform::Win32;
    const bool mac = platform == StylosInputPlatform::MacI386;
    const std::uint64_t node_limit = retas::capacity::counter, ref_limit = retas::capacity::counter;
    budget(storage, 16 * wire + 4096 * 512, max_bytes, "Vector line width storage limit");
    budget(work, drawing ? vector_graph_detail::drawing_parse_work(original, stop) : 8 * wire, max_work,
           "Vector line width parsing work limit");
    std::optional<VectorShapeArchive> shape;
    std::optional<VectorPaintArchive> paint;
    VectorLineArchive base;
    if (original.family == 0x40002000u) {
        shape = decode_vector_shape_archive(original);
        paint = std::move(shape->paint);
        auto checked = original;
        std::erase_if(checked.planes, [](const Plane& p) { return bool(p.raster); });
        vector_geometry_detail::validate(checked, storage, work, stop);
    } else if (original.family == 0x21200000 || original.family == 0x20800000)
        paint = decode_vector_paint_archive(original);
    else if (history) {
        history->before.emplace(original);
        budget(storage, history->before->retained_bytes(), max_bytes, "Vector width history storage limit");
        budget(work, wire, max_work, "Vector width graph copy work limit");
        base = history->before->graph();
    } else
        base = decode_vector_line_archive(original);
    auto& a = paint ? paint->base : base;
    std::uint64_t nodes = a.vertices.size() + a.scales.size() + a.subcurves.size() + a.models.size() +
                          a.crosspoints.size() + a.lines.size(),
                  refs{};
    for (const auto& r : a.vertices)
        refs += r.value.subcurves.size();
    for (const auto& r : a.subcurves)
        refs += r.value.scales.size();
    for (const auto& r : a.models)
        refs += r.value.subcurves.size() + std::ranges::count_if(r.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& r : a.lines)
        refs += r.value.members.size();
    if (paint) {
        nodes += paint->loops.size() + paint->regions.size() + paint->faces.size() + paint->gradnodes.size() +
                 paint->gradations.size() + paint->textures.size();
        for (const auto& r : paint->loops)
            refs += r.value.members.size();
        for (const auto& r : paint->regions)
            refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
        refs += paint->border.vertices.size() + paint->border.models.size() + paint->border.regions.size();
    }
    if (shape)
        nodes += shape->shapes.size();
    if (nodes > node_limit || refs > ref_limit || original.planes.size() > retas::capacity::count)
        throw std::length_error("Vector line width graph limit");
    std::vector<int> candidates;
    std::map<int, std::size_t> plane_owners;
    std::vector<VectorBounds> dirty_planes(original.planes.size());
    const auto source_models = mutable_index(a.models);
    const auto source_lines = mutable_index(a.lines);
    const auto source_subs = mutable_index(a.subcurves);
    const auto source_vertices = mutable_index(a.vertices);
    const auto inside = [](int x, int y) {
        return std::abs(std::int64_t(x)) <= 134217727 && std::abs(std::int64_t(y)) <= 134217727;
    };
    bool checked_owner = false;
    for (std::size_t p = 0; p < original.planes.size(); ++p)
        if (line_plane(original.planes[p])) {
            poll(stop);
            if (!shape && !checked_owner) {
                budget(work, 4 * wire, max_work, "Vector width ownership work limit");
                (void)validated_vector_plane_line_references(original, p);
                checked_owner = true;
            }
            const auto topology = vector_line_plane_topology(original.planes[p]);
            const auto& ids = topology.lines;
            budget(refs, ids.size() + (drawing ? topology.vertices.size() + topology.models.size() : 0), ref_limit,
                   "Vector width plane reference limit");
            for (auto id : ids) {
                plane_owners.emplace(id, p);
                if (!selected_line(original.planes[p], caller == LineEditCaller::Batch))
                    continue;
                const auto& line = *source_lines.at(id);
                if (line.members.empty())
                    continue;
                candidates.push_back(id);
            }
        }
    const auto validate_chain = [&](const VectorLine& line) {
        for (auto member : line.members) {
            poll(stop);
            const auto& m = *source_models.at(member.model);
            if (m.subcurves.empty())
                throw std::invalid_argument("Vector width requires nonempty member chains");
            budget(work, 32 * (m.subcurves.size() + 1), max_work, "Vector width chain validation work limit");
            int last = source_subs.at(m.subcurves.front())->vertex_a;
            for (auto id : m.subcurves) {
                const auto& s = *source_subs.at(id);
                if (s.vertex_a < 0 || s.vertex_b < 0 || s.vertex_a != last)
                    throw std::invalid_argument("Invalid vector width model chain");
                last = s.vertex_b;
                const auto& va = *source_vertices.at(s.vertex_a);
                const auto& vb = *source_vertices.at(s.vertex_b);
                if (!inside(va.x, va.y) || !inside(vb.x, vb.y) || (!(m.flags & 1) && !inside(s.control_x, s.control_y)))
                    throw std::invalid_argument("Vector width coordinate outside bounded raw domain");
                budget(work, va.subcurves.size() + vb.subcurves.size(), max_work,
                       "Vector width adjacency validation work limit");
                if (std::ranges::find(va.subcurves, id) == va.subcurves.end() ||
                    std::ranges::find(vb.subcurves, id) == vb.subcurves.end())
                    throw std::invalid_argument("Vector width adjacency lacks reciprocal span");
            }
        }
    };
    using numeric_detail::binary64;
    double value = settings.type == 2   ? settings.mult
                   : settings.type == 3 ? settings.div
                   : metric             ? (settings.type == 0   ? settings.add_mm
                                           : settings.type == 1 ? settings.sub_mm
                                                                : settings.const_mm)
                                        : double(settings.type == 0   ? settings.add_px
                                                 : settings.type == 1 ? settings.sub_px
                                                                      : settings.const_px);
    if (!std::isfinite(value) || value < 0)
        throw std::invalid_argument("Invalid vector line width setting");
    if (settings.type != 2 && settings.type != 3) {
        const double dpi = original.common.resolution;
        if (metric) {
            const double scaled = binary64(dpi * value);
            value = mac ? binary64(scaled / 25.4) : binary64(scaled * 0.03937007874015748);
        }
        const double child_dpi = binary64(dpi * 16);
        value = mac ? binary64(binary64(binary64(0.5 * value) * child_dpi) / dpi)
                    : binary64(binary64(binary64(value / dpi) * child_dpi) * 0.5);
    }
    const double transition =
        16. * (metric ? settings.transition_mm * original.common.resolution / 25.4 : settings.transition_px);
    if (settings.sampling == LineVolumeSettings::Sampling::Transition &&
        (!std::isfinite(transition) || transition < 0 || transition > std::numeric_limits<int>::max()))
        throw std::invalid_argument("Invalid line width transition length");
    const float delta = f32(value);
    WidthNodes scales(a, nodes, refs, wire, work, stop, original.runtime_vector_high_water[1]);
    auto models = mutable_index(a.models);
    auto subcurves = mutable_index(a.subcurves);
    auto lines = mutable_index(a.lines);
    Layer pool_state;
    pool_state.runtime_vector_high_water = original.runtime_vector_high_water;
    scales.node_limit = node_limit;
    scales.reference_limit = ref_limit;
    std::optional<vector_graph_detail::Editor> editor;
    if (drawing) {
        vector_graph_detail::OwnerLists empty(std::vector<int>{}, std::vector<int>{}, std::vector<int>{});
        editor.emplace(a, pool_state, std::move(empty), wire, nodes, refs, storage, work);
        editor->platform = platform;
        editor->budget.stop = stop;
        editor->node_limit = node_limit;
        editor->reference_limit = ref_limit;
        editor->indexed_lookup = true;
    }
    Rect region = bounds.value_or(full);
    if (region.width < 0 || region.height < 0)
        throw std::invalid_argument("Invalid vector width scope");
    const auto intersect = [](Rect a, Rect b) {
        const auto l = std::max<std::int64_t>(a.x, b.x), t = std::max<std::int64_t>(a.y, b.y),
                   r = std::min(std::int64_t(a.x) + a.width, std::int64_t(b.x) + b.width),
                   d = std::min(std::int64_t(a.y) + a.height, std::int64_t(b.y) + b.height);
        return Rect{int(l), int(t), int(std::max<std::int64_t>(0, r - l)), int(std::max<std::int64_t>(0, d - t))};
    };
    if (writes) {
        if (writes->width < 0 || writes->height < 0)
            throw std::invalid_argument("Invalid vector width write scope");
        region = intersect(region, *writes);
    }
    const auto raw = [](std::int64_t n) {
        const auto v = n * 16;
        if (v < std::numeric_limits<int>::min() || v > std::numeric_limits<int>::max())
            throw std::invalid_argument("Vector width scope exceeds raw domain");
        return int(v);
    };
    vector_probe_detail::Scope scope =
        vector_probe_detail::Scope::rectangle({raw(region.x), raw(region.y), raw(std::int64_t(region.x) + region.width),
                                               raw(std::int64_t(region.y) + region.height)});
    const vector_probe_detail::Budget query{work, stop};
    std::optional<BinaryMask> merged;
    if (mask && (mask->width() != full.width || mask->height() != full.height))
        throw std::invalid_argument("Vector width mask must use owner pixel coordinates");
    if (selection) {
        if (!selection->has_materialized_mask())
            throw std::invalid_argument("Vector width selection has no mask carrier");
        budget(storage,
               ((std::uint64_t(full.width) + 31) / 32) * full.height * 4 +
                   ((std::uint64_t(full.width) + 255) / 256) * ((std::uint64_t(full.height) + 255) / 256),
               max_bytes, "Vector width selection storage limit");
        const auto scan = intersect(intersect(region, selection->bounds()), full);
        query.charge(std::uint64_t(scan.width) * scan.height);
        merged.emplace(full.width, full.height);
        for (int y = scan.y; y < scan.y + scan.height; ++y) {
            poll(stop);
            for (int x = scan.x; x < scan.x + scan.width; ++x)
                if (selection->contains(x, y) && (!mask || mask->test(x, y)))
                    merged->set(x, y);
        }
        scope = vector_probe_detail::Scope::masked(*merged, 16, {0, 0}, region, query);
    } else if (mask)
        scope = vector_probe_detail::Scope::masked(*mask, 16, {0, 0}, region, query);
    if (native_scope)
        scope = *native_scope;
    const vector_probe_detail::Graph graph(a, query, platform);
    const bool direct = direct_override.value_or(caller != LineEditCaller::Tool || settings.whole_line != 0);
    for (auto id : candidates) {
        poll(stop);
        auto& line = *lines.at(id);
        if (marked) {
            bool hit = false;
            query.charge(line.members.size() + 1);
            for (auto member : line.members)
                if (models.at(member.model)->flags & 0x10000) {
                    hit = true;
                    break;
                }
            if (!hit)
                continue;
        } else if (!graph.line_matches(line, scope, false, query))
            continue;
        validate_chain(line);
        const auto old = line.archived_bounds;
        const float base = std::bit_cast<float>(line.half_width_bits);
        if (!std::isfinite(base) || base < 0)
            throw std::invalid_argument("Invalid vector line base width");
        float width = base;
        const auto each = [&](auto visit) {
            for (auto member : line.members) {
                poll(stop);
                auto& model = *models.at(member.model);
                budget(work, 32 * (model.subcurves.size() + 1), max_work, "Vector width rewrite work limit");
                for (auto sub : model.subcurves)
                    visit(model, *subcurves.at(sub));
            }
        };
        if (!direct)
            region_width(line, settings, delta, graph, scope, scales, models, subcurves, work, stop, marked, platform,
                         transition);
        else if (settings.type <= 1) {
            if (models.at(line.members.front().model)->flags & 2)
                width = f32(settings.type ? std::max(settings.keep_core ? std::min(double(base), 8.) : 1.,
                                                     binary64(double(base) - delta))
                                          : binary64(double(base) + delta));
            else {
                if (base == 0)
                    throw std::invalid_argument("Vector variable width has zero base");
                const double quotient = mac ? double(delta / base) : binary64(double(delta) / base);
                float maximum{};
                each([&](VectorModelCurve&, VectorSubcurve& sub) {
                    budget(work, 32 * sub.scales.size(), max_work, "Vector width profile work limit");
                    for (auto node : sub.scales) {
                        poll(stop);
                        auto& bits = scales.records.at(node).value.scale_bits;
                        const auto before = std::bit_cast<float>(bits);
                        const double changed =
                            settings.type ? binary64(double(before) - quotient) : binary64(double(before) + quotient);
                        const double lower = settings.keep_core ? std::min(double(before), 8. / base) : 0.;
                        const float after = f32(settings.type && changed < lower ? lower : changed);
                        bits = std::bit_cast<std::uint32_t>(after);
                        if (!settings.type && changed > maximum)
                            maximum = after;
                    }
                });
                if (!settings.type && maximum > 5) {
                    const float normal = f32(binary64(5.0 / maximum));
                    each([&](VectorModelCurve& model, VectorSubcurve& sub) {
                        model.flags &= ~2u;
                        budget(work, 32 * (sub.scales.size() + 2), max_work, "Vector width normalization work limit");
                        if (sub.scales.empty()) {
                            sub.scales = {scales.create(normal, 0), scales.create(normal, 1)};
                        } else
                            for (auto node : sub.scales) {
                                poll(stop);
                                auto& bits = scales.records.at(node).value.scale_bits;
                                bits = std::bit_cast<std::uint32_t>(
                                    f32(binary64(double(std::bit_cast<float>(bits)) * normal)));
                            }
                    });
                    width = f32(binary64(double(base) / normal));
                }
            }
        } else if (settings.type <= 3)
            width = f32(binary64(double(base) * delta));
        else {
            width = delta;
            each([&](VectorModelCurve& model, VectorSubcurve& sub) {
                model.flags |= 2;
                for (auto node : sub.scales)
                    scales.release(node);
                sub.scales.clear();
            });
        }
        if (direct)
            line.half_width_bits = std::bit_cast<std::uint32_t>(width);
        unite(dirty_planes[plane_owners.at(id)], old);
        scales.publish(a);
        vector_edit_detail::rebuild_line_endpoints(a, pool_state, id, plane_owners, wire, nodes, refs, storage, work,
                                                   stop, editor ? &*editor : nullptr);
        vector_geometry_detail::rebuild_lines(a, {id}, work, stop);
        unite(dirty_planes[plane_owners.at(id)], line.archived_bounds);
        result.performed = true;
    }
    poll(stop);
    if (result.performed) {
        VectorBounds pixels{};
        for (std::size_t p = 0; p < original.planes.size(); ++p)
            if (selected_line(original.planes[p], caller == LineEditCaller::Batch)) {
                const auto b = dirty_planes[p];
                if (b.left < b.right && b.top < b.bottom)
                    result.vector_damage.push_back({p, {b.left, b.top, b.right, b.bottom}});
                unite(pixels, {b.left / 16, b.top / 16, b.right / 16 + 1, b.bottom / 16 + 1});
            }
        auto output = data;
        auto& layer = output.layers.at(std::size_t(data.current_layer));
        if (shape) {
            shape->paint = std::move(*paint);
            store_vector_shape_archive(layer, *shape);
        } else if (paint)
            store_vector_paint_archive(layer, *paint);
        else if (history) {
            history->after.emplace(std::move(a));
            layer.specific = history->after->wire();
            budget(storage, history->after->retained_bytes(), max_bytes, "Vector width result storage limit");
            budget(work, layer.specific.size(), max_work, "Vector width result encoding work limit");
            if (editor && editor->verify_endpoint_output)
                vector_tool_output_detail::admit_output(layer, nullptr, storage, work, stop,
                                                        vector_tool_output_detail::PaintProfile::StylosDrawing,
                                                        &history->after->graph());
            history->work = work;
        } else
            layer.specific = encode_vector_line_archive(a);
        layer.runtime_vector_high_water = pool_state.runtime_vector_high_water;
        layer.runtime_vector_high_water[1] = scales.high;
        poll(stop);
        data = std::move(output);
        result.dirty = {pixels.left, pixels.top, pixels.right - pixels.left, pixels.bottom - pixels.top};
    }
    return result;
}
}  // namespace
bool can_apply_line_volume(const DocumentData& data, const LineVolumeSettings& settings, LineEditCaller caller) {
    if (settings.type < 0 || settings.type > 4 || data.current_layer < 0 ||
        data.current_layer >= int(data.layers.size()) || !std::isfinite(data.base.dpi) || data.base.dpi <= 0)
        return false;
    const auto& owner = data.layers[std::size_t(data.current_layer)];
    const auto* current = data.active_plane();
    if (vector_owner(owner, caller == LineEditCaller::Batch)) {
        if (owner.opaque || !owner.common.flags[1] || (caller == LineEditCaller::Tool && owner.common.flags[0]) ||
            !std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 ||
            (caller != LineEditCaller::Batch && (!current || current->common.opacity_mode == 4 ||
                                                 (caller == LineEditCaller::Tool && !current->common.flags[1]) ||
                                                 !vector_plane(*current, owner.common.resolution))))
            return false;
        for (const auto& p : owner.planes)
            if (selected_line(p, caller == LineEditCaller::Batch) && !vector_plane(p, owner.common.resolution))
                return false;
        return true;
    }
    if (settings.type > 1)
        return false;
    if (owner.opaque || !owner.common.flags[1] || (caller == LineEditCaller::Tool && owner.common.flags[0]) ||
        (owner.family & 0x40000000u) || !std::isfinite(owner.common.resolution) || owner.common.resolution <= 0 ||
        (caller != LineEditCaller::Batch &&
         (!current || (caller == LineEditCaller::Tool && !current->common.flags[1]) ||
          current->common.opacity_mode == 4 || !supported(*current))))
        return false;
    // The native active runner visits the current owner's visible marked
    // planes, not just current_plane. Reject an unsupported member before any
    // sibling mutation; raster ROI and physical-mask mapping use each target DPI.
    for (const auto& plane : owner.planes)
        if (selected(plane, caller == LineEditCaller::Batch) && !supported(plane))
            return false;
    return true;
}
LineVolumeResult apply_line_volume(DocumentData& data, const LineVolumeSettings& settings, bool metric,
                                   const std::optional<Rect>& bounds, const BinaryMask* mask,
                                   const std::optional<Rect>& write_bounds, std::stop_token stop, LineEditCaller caller,
                                   const std::optional<RasterSelection>& selection) {
    LineVolumeResult result;
    try {
        if (!can_apply_line_volume(data, settings, caller))
            throw std::invalid_argument("当前线宽模式需要可见、同分辨率的32/64位光栅目标；光栅仅支持增粗和减细。");
        if (vector_owner(data.layers[std::size_t(data.current_layer)], caller == LineEditCaller::Batch))
            return vector_width(data, settings, metric, bounds, mask, write_bounds, stop, caller, selection);
        const auto& source_owner = data.layers[std::size_t(data.current_layer)];
        if (mask && (mask->width() != source_owner.common.width || mask->height() != source_owner.common.height))
            throw std::invalid_argument("线宽范围遮罩尺寸无效。");
        poll(stop);
        const double amount_mm = settings.type ? settings.sub_mm : settings.add_mm;
        const int amount_px = settings.type ? settings.sub_px : settings.add_px;
        if (caller == LineEditCaller::Batch ? (metric ? (!std::isfinite(amount_mm) || amount_mm < 0) : amount_px < 0)
                                            : (metric ? (!std::isfinite(amount_mm) || amount_mm < .01 || amount_mm > 2)
                                                      : (amount_px < 1 || amount_px > 20)))
            throw std::invalid_argument("增加或减少的线宽超出支持范围。");
        using numeric_detail::binary64;
        const double width = metric
                                 ? binary64(binary64(source_owner.common.resolution * amount_mm) * 0.03937007874015748)
                                 : double(amount_px);
        const auto radius_for = [&](const Raster& source) {
            const double scaled = binary64(binary64(width * ((settings.type || source.depth == 1) ? .35 : .5)) *
                                           binary64(source.resolution / source_owner.common.resolution));
            if (!std::isfinite(scaled) || scaled < 0 || scaled > 4096)
                throw std::invalid_argument("线宽半径超出支持范围。");
            return int(scaled);
        };
        const auto work = bounds.value_or(Rect{0, 0, source_owner.common.width, source_owner.common.height});
        const auto map_rect = [&](Rect r, double ratio) {
            const auto edge = [&](double value) {
                value = std::trunc(binary64(value * ratio));
                if (!std::isfinite(value) || value < INT32_MIN || value > INT32_MAX)
                    throw std::invalid_argument("LineVolume DPI geometry exceeds int32");
                return int(value);
            };
            const int x = edge(r.x), y = edge(r.y), right = edge(double(r.x) + r.width),
                      bottom = edge(double(r.y) + r.height);
            if (std::int64_t(right) - x > INT32_MAX || std::int64_t(right) - x < INT32_MIN ||
                std::int64_t(bottom) - y > INT32_MAX || std::int64_t(bottom) - y < INT32_MIN)
                throw std::invalid_argument("LineVolume DPI extent exceeds int32");
            return Rect{x, y, right - x, bottom - y};
        };
        if (selection && !selection->has_materialized_mask())
            throw std::invalid_argument("LineVolume selection lacks its actual mask");
        // Rebuild resource boundary, not a native arithmetic clamp. Preserve
        // all iteration/tile semantics for accepted work and reject before
        // any plane runs; even a tiny ROI can have an enormous finite DPI.
        constexpr std::uint64_t max_work = retas::capacity::counter;
        std::uint64_t remaining = max_work;
        for (const auto& plane : data.layers[std::size_t(data.current_layer)].planes) {
            if (!selected(plane, caller == LineEditCaller::Batch))
                continue;
            poll(stop);
            const auto& source = *plane.raster;
            validate(source);
            const auto area =
                clip(map_rect(work, binary64(source.resolution / source_owner.common.resolution)), source);
            if (area.empty())
                continue;
            const int radius = radius_for(source);
            if (!radius)
                continue;
            const auto pixels = std::uint64_t(area.right - area.left) * std::uint64_t(area.bottom - area.top);
            const auto cost = pixels * std::uint64_t(settings.type || source.depth == 1 ? 2 * radius + 2 : radius + 2);
            if (cost > remaining)
                throw std::invalid_argument("线宽操作超出支持的计算范围，请减小调整量或作用范围。");
            remaining -= cost;
        }
        auto staged = data;
        auto& owner = staged.layers[std::size_t(staged.current_layer)];
        struct Damage {
            std::int64_t left{INT32_MAX}, top{INT32_MAX}, right{}, bottom{};
        } dirty;
        for (std::size_t plane_index = 0; plane_index < owner.planes.size(); ++plane_index) {
            auto& plane = owner.planes[plane_index];
            if (!selected(plane, caller == LineEditCaller::Batch))
                continue;
            poll(stop);
            const auto& source = *plane.raster;
            const auto area =
                clip(map_rect(work, binary64(source.resolution / source_owner.common.resolution)), source);
            const int radius = radius_for(source);
            const auto emitted = area.empty() || !radius
                                     ? Rect{}
                                     : map_rect({area.left, area.top, area.right - area.left, area.bottom - area.top},
                                                binary64(source_owner.common.resolution / source.resolution));
            dirty.left = std::min(dirty.left, std::int64_t(emitted.x));
            dirty.top = std::min(dirty.top, std::int64_t(emitted.y));
            dirty.right = std::max(dirty.right, std::int64_t(emitted.x) + emitted.width + 1);
            dirty.bottom = std::max(dirty.bottom, std::int64_t(emitted.y) + emitted.height + 1);
            if (dirty.right > INT32_MAX || dirty.bottom > INT32_MAX || dirty.right - dirty.left > INT32_MAX ||
                dirty.bottom - dirty.top > INT32_MAX)
                throw std::invalid_argument("LineVolume damage exceeds int32");
            if (area.empty() || !radius)
                continue;
            result.raster_damage.push_back(
                {plane_index, {area.left, area.top, area.right - area.left, area.bottom - area.top}});
            Area writes = area;
            if (write_bounds) {
                const auto r = *write_bounds;
                if (r.width <= 0 || r.height <= 0)
                    writes = {};
                else {
                    const auto ratio = binary64(source.resolution / source_owner.common.resolution);
                    const auto edge = [&](double value, int limit) {
                        return int(std::clamp(std::trunc(binary64(value * ratio)), 0.0, double(limit)));
                    };
                    writes = {edge(r.x, source.width), edge(r.y, source.height),
                              edge(double(r.x) + r.width, source.width), edge(double(r.y) + r.height, source.height)};
                }
            }
            if (source.depth == 2 || source.depth == 16 || source.depth == 24) {
                // 585B99 has no final pixel leaf for these depths. A nonempty
                // executed ROI still publishes the native performed/history.
                result.performed = true;
                continue;
            }
            const auto output = settings.type ? contract(source, radius, area, plane.common.opacity_mode == 5, stop)
                                : source.depth == 1
                                    ? expand_bits(source, radius, area, stop)
                                    : expand(source, radius, area, plane.common.opacity_mode == 5, stop);
            auto merged = source;
            blocks(area, [&](TileCoord tile, Area part) {
                poll(stop);
                if (!settings.type && !output.tiles.contains(tile))
                    return;
                for (int y = part.top; y < part.bottom; ++y)
                    for (int x = part.left; x < part.right; ++x) {
                        if (x < writes.left || x >= writes.right || y < writes.top || y >= writes.bottom)
                            continue;
                        const auto ratio = binary64(source_owner.common.resolution / source.resolution);
                        const int mx = int(std::trunc(binary64(x * ratio))), my = int(std::trunc(binary64(y * ratio)));
                        if (mask && !mask->test(mx, my))
                            continue;
                        if (selection) {
                            selection_detail::MaskView view{*selection, source_owner.common.width,
                                                            source_owner.common.height};
                            const auto offset = view.offset();
                            const auto sx = std::int64_t(mx) + offset[0], sy = std::int64_t(my) + offset[1];
                            if (sx < 0 || sy < 0 || sx >= view.width() || sy >= view.height() ||
                                !view.test(int(sx), int(sy)))
                                continue;
                        }
                        const auto pixel = native_color(output, x, y);
                        if (source.depth < 32 ? offscreen_detail::color_word(pixel, source.depth) !=
                                                    selection_detail::raw_pixel(source, x, y)
                                              : pixel != source.pixel(x, y))
                            ++result.changed_pixels;
                        store_native(merged, x, y, pixel);  // Includes native absent-block materialization.
                    }
            });
            plane.raster = std::move(merged);
            plane.pixels_changed = true;
            result.performed = true;
        }
        poll(stop);
        if (result.performed) {
            result.dirty = {int(dirty.left), int(dirty.top), int(dirty.right - dirty.left),
                            int(dirty.bottom - dirty.top)};
            data = std::move(staged);
        }
        return result;
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
        return result;
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
LineVolumeResult execute_line_volume(Document& document, const LineVolumeSettings& settings, bool metric,
                                     std::stop_token stop) {
    return execute_scoped_line_volume(document, settings, metric, {}, nullptr, {}, stop, LineEditCaller::Menu);
}
static LineVolumeResult execute_width_scope(Document& document, const LineVolumeSettings& settings, bool metric,
                                            const std::optional<Rect>& bounds, const BinaryMask* mask,
                                            const std::optional<Rect>& writes, std::stop_token stop,
                                            LineEditCaller caller, const std::optional<RasterSelection>& selection,
                                            bool canvas, StylosInputPlatform platform) {
    LineVolumeResult result;
    try {
        poll(stop);
        if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
            document.has_vanishing_point_move())
            throw std::invalid_argument("Line width requires settled document sessions");
        const auto attached_generation = document.attached_temporary_generation();
        auto candidate = document.data;
        const auto index = std::size_t(candidate.current_layer);
        const bool drawing = caller == LineEditCaller::Tool && stylos_filter_detail::is_drawing(candidate);
        if ((canvas || platform != StylosInputPlatform::Win32) && !drawing)
            throw std::invalid_argument("Stylos width needs a drawing with native Vert-Line children");
        DrawingWidthHistory history;
        history.platform = platform;
        std::shared_ptr<const AttachedTemporaryLayers> cleared;
        if (drawing) {
            if (!can_apply_line_volume(candidate, settings, caller))
                throw std::invalid_argument("Unsupported Stylos drawing width target");
            if (canvas) {
                const auto& owner = candidate.layers[index].common;
                const auto carrier = vector_temporary_detail::common(document, owner);
                cleared = vector_temporary_detail::cleared(document, carrier, 1, false);
                stylos_filter_detail::Range range;
                if (!range.prepare(document, carrier, *bounds, mask, {}, stop)) {
                    vector_temporary_detail::publish_if_current(document, cleared, attached_generation);
                    return result;
                }
                const auto scope = range.bind(owner, carrier, stylos_filter_detail::Tool::Width, stop);
                result = vector_width(candidate, settings, metric, range.bounds, nullptr, {}, stop, caller, {}, &scope,
                                      false, {}, range.work, &history, range.storage);
            } else
                result = vector_width(candidate, settings, metric, bounds, mask, writes, stop, caller, selection,
                                      nullptr, false, {}, 0, &history);
        } else
            result = apply_line_volume(candidate, settings, metric, bounds, mask, writes, stop, caller, selection);
        if (!result.handled || result.cancelled)
            return result;
        if (!result.performed) {
            if (cleared)
                vector_temporary_detail::publish_if_current(document, cleared, attached_generation);
            return result;
        }
        poll(stop);
        if (drawing) {
            // The drawing tool binds one history item per damaged Vert child in saved order.
            std::vector<BatchContentTarget> targets;
            for (const auto& damage : result.vector_damage) {
                BatchContentTarget target;
                target.layer = index;
                target.vector_content = true;
                target.vector_draw_history = true;
                target.vector_plane = damage.plane;
                target.vector_damage = damage.raw_edges;
                target.original_drawing = &*history.before;
                target.encoded_drawing = &*history.after;
                targets.push_back(std::move(target));
            }
            result.history_recorded = !targets.empty();
            document.publish_batch_content(
                std::move(candidate), targets, true, "Line width", stop,
                {history.before->retained_bytes() + history.after->retained_bytes(), history.work});
            if (cleared)
                vector_temporary_detail::publish_if_current(document, cleared, attached_generation);
        } else {
            auto staged = document;
            staged.data = std::move(candidate);
            staged.commit(document.data, "Line width", HistorySelection::PreserveCurrent);
            poll(stop);
            document = std::move(staged);
            result.history_recorded = true;
        }
        return result;
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
        return result;
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
LineVolumeResult execute_scoped_line_volume(Document& document, const LineVolumeSettings& settings, bool metric,
                                            const std::optional<Rect>& bounds, const BinaryMask* mask,
                                            const std::optional<Rect>& writes, std::stop_token stop,
                                            LineEditCaller caller, const std::optional<RasterSelection>& selection) {
    return execute_scoped_line_volume(document, settings, metric, bounds, mask, writes, stop, caller, selection,
                                      StylosInputPlatform::Win32);
}
LineVolumeResult execute_scoped_line_volume(Document& document, const LineVolumeSettings& settings, bool metric,
                                            const std::optional<Rect>& bounds, const BinaryMask* mask,
                                            const std::optional<Rect>& writes, std::stop_token stop,
                                            LineEditCaller caller, const std::optional<RasterSelection>& selection,
                                            StylosInputPlatform platform) {
    return execute_width_scope(document, settings, metric, bounds, mask, writes, stop, caller, selection, false,
                               platform);
}

LineVolumeResult execute_stylos_line_volume(Document& document, const LineVolumeSettings& settings, bool metric,
                                            Rect bounds, const BinaryMask* mask, std::stop_token stop,
                                            StylosInputPlatform platform) {
    return execute_width_scope(document, settings, metric, bounds, mask, {}, stop, LineEditCaller::Tool, {}, true,
                               platform);
}
LineVolumeResult execute_line_volume_menu(Document& document, const LineVolumeSettings& settings, bool metric,
                                          const LineVolumeMenuPacket& packet, std::stop_token stop) {
    LineVolumeResult result;
    try {
        poll(stop);
        if (document.has_floating_selection() || document.has_floating_transform() || document.has_frame_move() ||
            document.has_vanishing_point_move())
            throw std::invalid_argument("Line width requires settled document sessions");
        if (!can_apply_line_volume(document.data, settings, LineEditCaller::Menu))
            throw std::invalid_argument("Unsupported native line width menu target");
        const auto& owner = document.data.layers[std::size_t(document.data.current_layer)];
        const auto& selected = document.region_selection;
        if (selected.state < SelectionLayerState::Cleared || selected.state > SelectionLayerState::VectorIndicated)
            throw std::invalid_argument("Invalid native line width selection state");
        const bool vector = vector_owner(owner), marked = vector && !(packet.application_flags & 1) &&
                                                          packet.vector_indication.value_or(owner.common.flags[3] != 0);
        bool direct = settings.whole_line != 0;
        if (vector && !(packet.application_flags & 1)) {
            if (marked)
                direct = (packet.application_flags & 0x20) != 0;
            else if (selected.active())
                return result;
            else
                direct = true;
        }
        vector_probe_detail::Scope scope;
        std::uint64_t setup_work{};
        std::optional<RasterSelection> coverage;
        Rect bounds;
        if (!marked) {
            const auto origin = packet.reference_origin.value_or(selected.origin);
            const auto dx = std::int64_t(origin[0]) - owner.common.x, dy = std::int64_t(origin[1]) - owner.common.y;
            Rect source = selected.bounds;
            if (!selected.active()) {
                if (packet.reference_bounds)
                    source = *packet.reference_bounds;
                else {
                    const auto size =
                        selection_carrier_size(selected, document.data.base.width(), document.data.base.height());
                    source = {0, 0, size[0], size[1]};
                }
            }
            if (source.width < 0 || source.height < 0)
                throw std::invalid_argument("Invalid native line width selection bounds");
            const auto integer = [](std::int64_t n) {
                if (n < std::numeric_limits<int>::min() || n > std::numeric_limits<int>::max())
                    throw std::invalid_argument("Native line width scope exceeds signed32 domain");
                return int(n);
            };
            bounds = {integer(std::int64_t(source.x) + dx), integer(std::int64_t(source.y) + dy), source.width,
                      source.height};
            if (selected.state == SelectionLayerState::Mask || selected.state == SelectionLayerState::VectorIndicated) {
                if (!selected.mask)
                    throw std::invalid_argument("Native line width selection has no mask carrier");
                (void)selection_carrier_size(selected, document.data.base.width(), document.data.base.height());
                if (vector)
                    scope = vector_menu_scope_detail::selection(selected, {dx, dy}, source, owner.common.resolution,
                                                                selection_carrier_dpi(selected, document.data.base.dpi),
                                                                {setup_work, stop});
                else {
                    auto projected = selected;
                    projected.origin = origin;
                    coverage = project_selection(projected, {owner.common.x, owner.common.y}, owner.common.width,
                                                 owner.common.height);
                }
            } else if (vector)
                scope = vector_probe_detail::Scope::rectangle({integer(std::int64_t(bounds.x) * 16),
                                                               integer(std::int64_t(bounds.y) * 16),
                                                               integer((std::int64_t(bounds.x) + bounds.width) * 16),
                                                               integer((std::int64_t(bounds.y) + bounds.height) * 16)});
        }
        auto candidate = document;
        if (vector)
            result = vector_width(candidate.data, settings, metric, {}, nullptr, {}, stop, LineEditCaller::Menu, {},
                                  &scope, marked, direct, setup_work);
        else
            result = apply_line_volume(candidate.data, settings, metric, bounds, nullptr, {}, stop,
                                       LineEditCaller::Menu, coverage);
        if (!result.handled || result.cancelled || !result.performed)
            return result;
        poll(stop);
        candidate.commit(document.data, "Line width", HistorySelection::PreserveCurrent);
        poll(stop);
        document = std::move(candidate);
        result.history_recorded = true;
        return result;
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
        return result;
    } catch (const std::exception& e) {
        result = {};
        if (stop.stop_requested())
            result.cancelled = true;
        else {
            result.handled = false;
            result.error = e.what();
        }
        return result;
    }
}
}  // namespace retas
