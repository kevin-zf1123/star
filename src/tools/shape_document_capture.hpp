#pragma once
#include "retas/capacity.hpp"
#include "../document/modal_document_guard.hpp"
#include <algorithm>
#include <map>
#include <cstring>

namespace retas::shape_capture_detail {
constexpr std::uint64_t max_storage = retas::capacity::bytes, max_work = retas::capacity::counter;
struct Costs {
    std::uint64_t storage{}, work{}, bytes{}, shared_references{};
};
using Pair = std::pair<const Bytes*, const Bytes*>;
inline void add(std::uint64_t& n, std::uint64_t amount, std::uint64_t cap, const char* error) {
    modal_detail::charge(n, amount, cap, error);
}
inline void layout(const DocumentData& root, Costs& c) {
    modal_detail::visit_snapshots(root, [&](const DocumentData& d) {
        if (d.layers.size() > retas::capacity::count)
            throw std::length_error("SHAP capture layer count overflow");
        const auto bytes = [&](const Bytes& b) {
            add(c.bytes, b.size(), max_storage, "SHAP capture metadata size overflow");
        };
        const auto common = [&](const CommonElement& v) {
            bytes(v.name);
            bytes(v.suffix);
        };
        add(c.bytes,
            sizeof(DocumentData) + d.layers.size() * sizeof(Layer),
            max_storage,
            "SHAP capture metadata size overflow");
        bytes(d.base.suffix);
        bytes(d.preview);
        bytes(d.layer_suffix);
        bytes(d.trailing);
        if (d.original)
            ++c.shared_references;
        for (const auto& l : d.layers) {
            common(l.common);
            add(c.bytes,
                vector_runtime_detail::face_colors_storage(l),
                max_storage,
                "SHAP runtime Face colors size overflow");
            bytes(l.specific);
            bytes(l.suffix);
            bytes(l.plane_suffix);
            bytes(l.opaque_record);
            if (l.planes.size() > retas::capacity::count)
                throw std::length_error("SHAP capture plane count overflow");
            add(c.bytes, l.planes.size() * sizeof(Plane), max_storage, "SHAP capture metadata size overflow");
            for (const auto& p : l.planes) {
                common(p.common);
                bytes(p.specific);
                bytes(p.suffix);
                bytes(p.opaque_record);
                add(c.bytes,
                    adjust_render_detail::cache_storage(p),
                    max_storage,
                    "SHAP Adjust cache size overflow");
                if (p.raster) {
                    add(c.bytes,
                        p.raster->tiles.size() * 96ull,
                        max_storage,
                        "SHAP capture tile metadata size overflow");
                    add(c.shared_references,
                        p.raster->tiles.size(),
                        max_storage / 96,
                        "SHAP capture backing references exceed budget");
                    for (const auto& [key, tile] : p.raster->tiles) {
                        (void)key;
                        if (!tile)
                            throw std::invalid_argument("SHAP capture null raster backing");
                    }
                }
            }
        }
    });
}
inline void shared_bytes(const DocumentData& root, std::vector<const Bytes*>& out, std::uint64_t references) {
    modal_detail::visit_snapshots(root, [&](const DocumentData& d) {
        const auto append = [&](const Bytes* bytes) {
            if (!bytes)
                throw std::invalid_argument("SHAP null backing appeared during census");
            if (out.size() >= references)
                throw std::length_error("SHAP backing references changed during census");
            out.push_back(bytes);
        };
        if (d.original)
            append(d.original.get());
        for (const auto& l : d.layers)
            for (const auto& p : l.planes)
                if (p.raster)
                    for (const auto& [key, tile] : p.raster->tiles) {
                        (void)key;
                        append(tile.get());
                    }
    });
}
inline Costs raster_costs(const DocumentData& d) {
    Costs c;
    layout(d, c);
    // Charge the pointer census, clone map and no-allocation comparison cache
    // before any one of those preparation containers allocates.
    add(c.storage, 96 * c.shared_references + 1024, max_storage, "SHAP witness metadata size overflow");
    if (c.shared_references && c.shared_references > max_work / c.shared_references)
        throw std::length_error("SHAP witness reference work overflow");
    add(c.work,
        c.bytes + 64 * c.shared_references + c.shared_references * c.shared_references,
        max_work,
        "SHAP witness metadata work overflow");
    std::vector<const Bytes*> pointers;
    pointers.reserve(std::size_t(c.shared_references));
    shared_bytes(d, pointers, c.shared_references);
    std::sort(pointers.begin(), pointers.end(), std::less<const Bytes*>{});
    const Bytes* previous{};
    for (const auto* p : pointers)
        if (p != previous) {
            add(c.bytes, p->size(), max_storage, "SHAP distinct backing size overflow");
            previous = p;
        }
    add(c.storage, 4 * c.bytes, max_storage, "SHAP complete witness staging size overflow");
    add(c.work, 6 * c.bytes, max_work, "SHAP complete witness work overflow");
    return c;
}
inline Costs vector_costs(const DocumentData& d, bool drawing = false) {
    Costs c;
    modal_detail::data_charge(d, c.bytes); // A drawing witness compares two unaligned 64-bit words at a time
    // (two loads and one comparison). Structural fields and short tails
    // are covered separately for each owner and child.
    if (drawing) {
        std::uint64_t count = 0;
        modal_detail::visit_snapshots(d, [&](const DocumentData& data) {
            add(count, 128, max_work, "SHAP field count overflow");
            for (const auto& layer : data.layers) {
                count += 64 + 64 * layer.planes.size() + vector_runtime_detail::face_colors_storage(layer);
                for (const auto& plane : layer.planes) {
                    count += adjust_render_detail::cache_storage(plane);
                    if (plane.raster)
                        count += 32 * plane.raster->tiles.size();
                }
            }
        });
        add(c.work, count, max_work, "SHAP drawing witness work overflow");
        add(c.work, 3 * ((c.bytes + 7) / 8), max_work, "SHAP drawing witness work overflow");
    } else
        add(c.work, 6 * c.bytes, max_work, "SHAP complete witness work overflow");
    Costs metadata;
    layout(d, metadata);
    c.shared_references = metadata.shared_references;
    add(c.storage, 96 * c.shared_references + 1024, max_storage, "SHAP vector clone-map storage overflow");
    add(c.work, 64 * c.shared_references, max_work, "SHAP vector clone-map work overflow");
    return c;
}
inline void mask_costs(const RegionSelection& s, Costs& c) {
    if (!s.mask)
        return;
    const auto w = s.mask->width(), h = s.mask->height();
    if (w < 0 || h < 0 || w > retas::capacity::extent || h > retas::capacity::extent)
        throw std::length_error("SHAP captured mask dimensions overflow");
    const auto width = std::uint64_t(w), height = std::uint64_t(h),
               blocks = ((width + 255) / 256) * ((height + 255) / 256);
    const auto bytes = sizeof(BinaryMask) + ((width + 31) / 32) * height * 4 + blocks;
    add(c.storage, bytes, max_storage, "SHAP immutable mask storage overflow");
    add(c.work, 8 * (width * height + blocks) + bytes, max_work, "SHAP immutable mask work overflow");
}
inline DocumentData raster_frozen(const DocumentData& d, std::map<const Bytes*, std::shared_ptr<Bytes>>& clones) {
    return modal_detail::clone_snapshots(d, [&](DocumentData& out) {
        const auto freeze = [&](const std::shared_ptr<const Bytes>& bytes) {
            if (!bytes)
                throw std::invalid_argument("SHAP null backing appeared during capture");
            auto i = clones.find(bytes.get());
            if (i != clones.end())
                return i->second;
            auto copy = std::make_shared<Bytes>(*bytes);
            clones.emplace(bytes.get(), copy);
            return copy;
        };
        if (out.original)
            out.original = freeze(out.original);
        for (auto& l : out.layers)
            for (auto& p : l.planes)
                if (p.raster)
                    for (auto& [key, tile] : p.raster->tiles) {
                        (void)key;
                        tile = freeze(tile);
                    }
    });
}
struct Comparison {
    std::vector<Pair>& pairs;
    std::size_t used{};
    std::uint64_t scanned{}, limit{};
    bool words{};
    bool bytes(const Bytes& a, const Bytes& b) {
        if (a.size() != b.size() || a.size() > limit - scanned)
            return false;
        scanned += a.size();
        if (!words)
            return a == b;
        std::size_t i = 0;
        for (; a.size() - i >= 8; i += 8) {
            std::uint64_t x, y;
            std::memcpy(&x, a.data() + i, 8);
            std::memcpy(&y, b.data() + i, 8);
            if (x != y)
                return false;
        }
        return i == a.size() || std::memcmp(a.data() + i, b.data() + i, a.size() - i) == 0;
    }
    bool backing(const Bytes& a, const Bytes& b) {
        if (words)
            return bytes(a, b); // The drawing ledger includes every logical reference.
        const Pair pair{&a, &b};
        for (std::size_t i = 0; i < used; ++i)
            if (pairs[i] == pair)
                return true;
        if (used == pairs.size() || !bytes(a, b))
            return false;
        pairs[used++] = pair;
        return true;
    }
    bool common(const CommonElement& a, const CommonElement& b) {
        // All fields, including NaN payloads, are current-data facts.
        return (!words || a.runtime_identity == b.runtime_identity) && a.width == b.width && a.height == b.height &&
               a.depth == b.depth && modal_detail::bits(a.resolution, b.resolution) && bytes(a.name, b.name) &&
               a.flags == b.flags && a.color == b.color && a.x == b.x && a.y == b.y &&
               modal_detail::length(a.position[0], b.position[0]) &&
               modal_detail::length(a.position[1], b.position[1]) && a.opacity == b.opacity &&
               a.opacity_mode == b.opacity_mode && a.field_14 == b.field_14 &&
               a.runtime_operable == b.runtime_operable && bytes(a.suffix, b.suffix);
    }
    bool data(const DocumentData& left, const DocumentData& right) {
        return modal_detail::same_snapshots(left, right, [&](const DocumentData& a, const DocumentData& b) {
            if (a.version != b.version || a.dga != b.dga || a.current_layer != b.current_layer ||
                a.layers.size() != b.layers.size() || !bytes(a.preview, b.preview) ||
                !bytes(a.layer_suffix, b.layer_suffix) || !bytes(a.trailing, b.trailing) ||
                a.unrestored_external_content != b.unrestored_external_content)
                return false;
            const auto& x = a.base;
            const auto& y = b.base;
            if (x.frame_mode != y.frame_mode || !modal_detail::bits(x.scale, y.scale) ||
                !modal_detail::bits(x.dpi, y.dpi) || !modal_detail::bits(x.dialog_dpi, y.dialog_dpi) ||
                x.flags != y.flags || !bytes(x.suffix, y.suffix))
                return false;
            for (std::size_t i = 0; i < 16; ++i)
                if (!modal_detail::length(x.lengths[i], y.lengths[i]))
                    return false;
            if (bool(a.original) != bool(b.original) || (a.original && !backing(*a.original, *b.original)) ||
                bool(a.original_content) != bool(b.original_content))
                return false;
            for (std::size_t i = 0; i < a.layers.size(); ++i) {
                const auto& l = a.layers[i];
                const auto& m = b.layers[i];
                if (l.opaque != m.opaque || l.family != m.family || !common(l.common, m.common) ||
                    !bytes(l.specific, m.specific) || !bytes(l.suffix, m.suffix) ||
                    !bytes(l.plane_suffix, m.plane_suffix) || !bytes(l.opaque_record, m.opaque_record) ||
                    l.current_plane != m.current_plane || l.visibility_modified != m.visibility_modified ||
                    l.runtime_vector_high_water != m.runtime_vector_high_water ||
                    !vector_runtime_detail::face_colors_equal(l, m) || l.planes.size() != m.planes.size())
                    return false;
                for (std::size_t k = 0; k < l.planes.size(); ++k) {
                    const auto& p = l.planes[k];
                    const auto& q = m.planes[k];
                    if (p.opaque != q.opaque || p.family != q.family ||
                        p.runtime_adjust_cache != q.runtime_adjust_cache || !common(p.common, q.common) ||
                        !bytes(p.specific, q.specific) || !bytes(p.suffix, q.suffix) ||
                        !bytes(p.opaque_record, q.opaque_record) || p.vanishing_modified != q.vanishing_modified ||
                        p.frame_modified != q.frame_modified || p.pixels_changed != q.pixels_changed ||
                        p.raster_modified != q.raster_modified || p.visibility_modified != q.visibility_modified ||
                        bool(p.raster) != bool(q.raster))
                        return false;
                    if (p.raster) {
                        const auto& r = *p.raster;
                        const auto& s = *q.raster;
                        if (r.width != s.width || r.height != s.height || r.depth != s.depth ||
                            !modal_detail::bits(r.resolution, s.resolution) || r.color_order != s.color_order ||
                            r.tiles.size() != s.tiles.size())
                            return false;
                        auto j = s.tiles.begin();
                        for (const auto& [key, tile] : r.tiles) {
                            if (key != j->first || !tile || !j->second || !backing(*tile, *j->second))
                                return false;
                            ++j;
                        }
                    }
                }
            }
            return true;
        });
    }
};
} // namespace retas::shape_capture_detail
