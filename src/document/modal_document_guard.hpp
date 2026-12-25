#pragma once
#include "retas/capacity.hpp"
#include "retas/document.hpp"
#include "retas/fill.hpp"
#include "../canvas/adjust_render.hpp"
#include <bit>
#include <map>

namespace retas {
// A modal tool stages one owner against a frozen document. Recheck its
// witness at adoption and preserve the live backing of all unrelated owners.
struct PreparedOwnerPublication {
    std::size_t layer;
    const DocumentData& source;
    std::function<bool()> current;
};
}  // namespace retas

namespace retas::modal_detail {
constexpr std::uint64_t max_bytes = retas::capacity::bytes, max_work = retas::capacity::counter;
inline void poll(std::stop_token stop) {
    if (stop.stop_requested())
        throw std::runtime_error("Modal document cancelled");
}
inline void charge(std::uint64_t& n, std::uint64_t amount, std::uint64_t cap, const char* message) {
    if (amount > cap - n)
        throw std::length_error(message);
    n += amount;
}
inline auto sessions(const Document& d) {
    return std::array{d.has_text_preview(), d.has_floating_transform(), d.has_frame_move(),
                      d.has_vanishing_point_move()};
}
inline bool bits(double a, double b) {
    return std::bit_cast<std::uint64_t>(a) == std::bit_cast<std::uint64_t>(b);
}
inline bool length(const Length& a, const Length& b) {
    return bits(a.value, b.value) && a.unit == b.unit && bits(a.reference, b.reference);
}
inline bool common(const CommonElement& a, const CommonElement& b) {
    return a.width == b.width && a.height == b.height && a.depth == b.depth && bits(a.resolution, b.resolution) &&
           a.name == b.name && a.flags == b.flags && a.color == b.color && a.x == b.x && a.y == b.y &&
           length(a.position[0], b.position[0]) && length(a.position[1], b.position[1]) && a.opacity == b.opacity &&
           a.opacity_mode == b.opacity_mode && a.field_14 == b.field_14 && a.suffix == b.suffix &&
           a.runtime_operable == b.runtime_operable;
}
inline bool raster_same(const Raster& a, const Raster& b) {
    if (a.width != b.width || a.height != b.height || a.depth != b.depth || !bits(a.resolution, b.resolution) ||
        a.color_order != b.color_order || a.tiles.size() != b.tiles.size())
        return false;
    auto j = b.tiles.begin();
    for (const auto& [key, tile] : a.tiles) {
        if (key != j->first || !tile || !j->second || *tile != *j->second)
            return false;
        ++j;
    }
    return true;
}
// original_content links saved document snapshots. A cycle is malformed.
// Use iteration so valid chains do not consume the call stack.
inline bool acyclic(const DocumentData& root) noexcept {
    const auto* slow = &root;
    const auto* fast = &root;
    while (fast && fast->original_content) {
        slow = slow->original_content.get();
        fast = fast->original_content->original_content.get();
        if (slow == fast)
            return false;
    }
    return true;
}
template <class F> void visit_snapshots(const DocumentData& root, F visit) {
    if (!acyclic(root))
        throw std::length_error("Cyclic document snapshots");
    for (auto* d = &root; d; d = d->original_content.get())
        visit(*d);
}
template <class F> bool same_snapshots(const DocumentData& a, const DocumentData& b, F equal) {
    if (!acyclic(a) || !acyclic(b))
        return false;
    auto* right = &b;
    for (auto* left = &a; left; left = left->original_content.get()) {
        if (!right || !equal(*left, *right))
            return false;
        right = right->original_content.get();
    }
    return !right;
}
// Only copied nodes use this deleter. Releasing a long chain schedules
// each last-owned successor for the current thread's outermost delete.
struct SnapshotNode final : DocumentData {
    SnapshotNode* pending{};
    explicit SnapshotNode(const DocumentData& d) : DocumentData(d) {}
    static void release(SnapshotNode* node) noexcept {
        static thread_local SnapshotNode* head{};
        static thread_local bool draining{};
        node->pending = head;
        head = node;
        if (draining)
            return;
        draining = true;
        while (head) {
            auto* current = head;
            head = current->pending;
            delete current;
        }
        draining = false;
    }
};
template <class F> DocumentData clone_snapshots(const DocumentData& root, F freeze) {
    std::size_t expected{};
    visit_snapshots(root, [&](const auto&) { ++expected; });
    DocumentData result = root;
    auto* tail = &result;
    for (;;) {
        // The copied pointer keeps the next source alive during allocation.
        freeze(*tail);
        --expected;
        if (bool(tail->original_content) != bool(expected))
            throw std::length_error("Document snapshot chain changed during capture");
        if (!tail->original_content)
            break;
        auto next = std::shared_ptr<SnapshotNode>(new SnapshotNode(*tail->original_content), SnapshotNode::release);
        tail->original_content = next;
        tail = next.get();
    }
    return result;
}
inline bool data_same(const DocumentData& left, const DocumentData& right) {
    return same_snapshots(left, right, [](const DocumentData& a, const DocumentData& b) {
        if (a.version != b.version || a.dga != b.dga || a.current_layer != b.current_layer ||
            a.layers.size() != b.layers.size() || a.preview != b.preview || a.layer_suffix != b.layer_suffix ||
            a.trailing != b.trailing || a.unrestored_external_content != b.unrestored_external_content)
            return false;
        const auto& x = a.base;
        const auto& y = b.base;
        if (x.frame_mode != y.frame_mode || !bits(x.scale, y.scale) || !bits(x.dpi, y.dpi) ||
            !bits(x.dialog_dpi, y.dialog_dpi) || x.flags != y.flags || x.suffix != y.suffix)
            return false;
        for (std::size_t i = 0; i < 16; ++i)
            if (!length(x.lengths[i], y.lengths[i]))
                return false;
        if (bool(a.original) != bool(b.original) || (a.original && *a.original != *b.original) ||
            bool(a.original_content) != bool(b.original_content))
            return false;
        for (std::size_t i = 0; i < a.layers.size(); ++i) {
            const auto& l = a.layers[i];
            const auto& m = b.layers[i];
            if (l.opaque != m.opaque || l.family != m.family || !common(l.common, m.common) ||
                l.specific != m.specific || l.suffix != m.suffix || l.plane_suffix != m.plane_suffix ||
                l.opaque_record != m.opaque_record || l.current_plane != m.current_plane ||
                l.visibility_modified != m.visibility_modified ||
                l.runtime_vector_high_water != m.runtime_vector_high_water ||
                !vector_runtime_detail::face_colors_equal(l, m) || l.planes.size() != m.planes.size())
                return false;
            for (std::size_t k = 0; k < l.planes.size(); ++k) {
                const auto& p = l.planes[k];
                const auto& q = m.planes[k];
                if (p.opaque != q.opaque || p.family != q.family || p.runtime_adjust_cache != q.runtime_adjust_cache ||
                    !common(p.common, q.common) || p.specific != q.specific || p.suffix != q.suffix ||
                    p.opaque_record != q.opaque_record || p.vanishing_modified != q.vanishing_modified ||
                    p.frame_modified != q.frame_modified || p.pixels_changed != q.pixels_changed ||
                    p.raster_modified != q.raster_modified || p.visibility_modified != q.visibility_modified ||
                    bool(p.raster) != bool(q.raster) || (p.raster && !raster_same(*p.raster, *q.raster)))
                    return false;
            }
        }
        return true;
    });
}
inline void bytes_charge(std::uint64_t& n, const Bytes& b) {
    charge(n, b.size(), max_bytes, "Modal document source bytes overflow");
}
inline void common_charge(std::uint64_t& n, const CommonElement& c) {
    bytes_charge(n, c.name);
    bytes_charge(n, c.suffix);
}
inline void layer_charge(const Layer& l, std::uint64_t& n, bool include_shared_backing = true) {
    common_charge(n, l.common);
    charge(n, vector_runtime_detail::face_colors_storage(l), max_bytes, "Runtime Face color backing size overflow");
    bytes_charge(n, l.specific);
    bytes_charge(n, l.suffix);
    bytes_charge(n, l.plane_suffix);
    bytes_charge(n, l.opaque_record);
    if (l.planes.size() > retas::capacity::count)
        throw std::length_error("Modal document plane count overflow");
    charge(n, l.planes.size() * sizeof(Plane), max_bytes, "Modal document plane metadata size overflow");
    for (const auto& p : l.planes) {
        common_charge(n, p.common);
        bytes_charge(n, p.specific);
        bytes_charge(n, p.suffix);
        bytes_charge(n, p.opaque_record);
        charge(n, adjust_render_detail::cache_storage(p), max_bytes, "Modal Adjust cache size overflow");
        if (p.raster) {
            const auto& r = *p.raster;
            charge(n, r.tiles.size() * 96ull, max_bytes, "Modal document tile metadata size overflow");
            for (const auto& [key, tile] : r.tiles) {
                (void)key;
                if (!tile)
                    throw std::invalid_argument("Modal document null raster tile");
                if (include_shared_backing)
                    charge(n, tile.byte_size(), max_bytes, "Modal document source bytes overflow");
            }
        }
    }
}
inline void data_charge(const DocumentData& root, std::uint64_t& n, bool include_shared_backing = true) {
    const auto account = [&](const DocumentData& d) {
        charge(n, sizeof(DocumentData), max_bytes, "Modal document source metadata size overflow");
        if (d.layers.size() > retas::capacity::count)
            throw std::length_error("Modal document layer count overflow");
        charge(n, d.layers.size() * sizeof(Layer), max_bytes, "Modal document layer metadata size overflow");
        bytes_charge(n, d.base.suffix);
        bytes_charge(n, d.preview);
        bytes_charge(n, d.layer_suffix);
        bytes_charge(n, d.trailing);
        if (include_shared_backing && d.original)
            bytes_charge(n, *d.original);
        for (const auto& layer : d.layers)
            layer_charge(layer, n, include_shared_backing);
    };
    if (include_shared_backing)
        visit_snapshots(root, account);
    else
        account(root);
}
inline DocumentData frozen(const DocumentData& d, std::stop_token stop, bool retain_text_caches = true) {
    poll(stop);
    std::map<const Bytes*, std::shared_ptr<Bytes>> clones;
    const auto freeze = [&](std::shared_ptr<const Bytes> source) {
        if (!source)
            throw std::invalid_argument("Modal document null backing");
        auto [it, created] = clones.try_emplace(source.get());
        if (created)
            it->second = std::make_shared<Bytes>(*source);
        return it->second;
    };
    return clone_snapshots(d, [&](DocumentData& copy) {
        poll(stop);
        if (copy.original)
            copy.original = freeze(copy.original);
        for (auto& l : copy.layers)
            for (auto& p : l.planes) {
                if (!retain_text_caches)
                    p.runtime_text_cache.reset();
                if (p.raster)
                    for (auto& [key, tile] : p.raster->tiles) {
                        (void)key;
                        poll(stop);
                        tile = freeze(tile);
                    }
            }
    });
}
inline bool selection_same(const RegionSelection& a, const RegionSelection& b, std::stop_token stop = {}) {
    if (a.state != b.state || a.bounds != b.bounds || a.origin != b.origin || a.carrier_size != b.carrier_size ||
        !bits(a.carrier_dpi, b.carrier_dpi) || bool(a.mask) != bool(b.mask))
        return false;
    if (!a.mask)
        return true;
    if (a.mask->width() != b.mask->width() || a.mask->height() != b.mask->height())
        return false;
    for (int y = 0; y < a.mask->height(); ++y) {
        poll(stop);
        for (int x = 0; x < a.mask->width(); ++x)
            if (a.mask->coverage(x, y) != b.mask->coverage(x, y))
                return false;
    }
    for (int y = 0; y < (a.mask->height() + 255) / 256; ++y) {
        poll(stop);
        for (int x = 0; x < (a.mask->width() + 255) / 256; ++x)
            if (a.mask->block_present(x, y) != b.mask->block_present(x, y))
                return false;
    }
    return true;
}

}  // namespace retas::modal_detail
