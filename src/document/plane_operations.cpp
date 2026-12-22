#include "retas/plane_operations.hpp"
#include "retas/legacy_text.hpp"
#include "../workflow/batch_columns.hpp"
#include "selection/selection_raster.hpp"
#include "modal_document_guard.hpp"
#include <bit>

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <string_view>

namespace retas {
namespace {

constexpr std::uint32_t ordinary_raster_layer = 0x10000100;
constexpr std::uint32_t ordinary_raster_plane = 0x10000001;
constexpr std::uint32_t binary_color_layer = 0x11000800;
constexpr std::uint32_t raster_color_plane = 0x12100001;
constexpr std::uint32_t binary_mainline_plane = 0x11110002;
constexpr std::uint32_t grad_mainline_plane = 0x11110001;
constexpr std::uint32_t plane_category_mask = 0x03000000;
constexpr std::uint32_t mainline_category = 0x01000000;
constexpr std::uint32_t color_category = 0x02000000;
constexpr std::size_t max_split_colors = 255;

struct Cancelled {};

bool visible_nonwhite(Pixel value) {
    return value.a != 0 && !(value.r == 65535 && value.g == 65535 && value.b == 65535);
}

class ColorPredicate {
    std::vector<Pixel> colors_;
    std::vector<std::uint64_t> rgb_colors_;
    bool other_{};

public:
    explicit ColorPredicate(const PlaneSplitSettings& settings) : other_(settings.other_colors != 0) {
        colors_.reserve(settings.colors.size());
        for (const auto& row : settings.colors) {
            if (!row.done)
                continue;
            colors_.push_back(row.color);
            rgb_colors_.push_back((std::uint64_t(row.color.r) << 32) | (std::uint64_t(row.color.g) << 16) |
                                  row.color.b);
        }
        std::sort(colors_.begin(), colors_.end());
        colors_.erase(std::unique(colors_.begin(), colors_.end()), colors_.end());
        std::sort(rgb_colors_.begin(), rgb_colors_.end());
        rgb_colors_.erase(std::unique(rgb_colors_.begin(), rgb_colors_.end()), rgb_colors_.end());
    }

    bool operator()(Pixel value, bool rgb_only = false) const {
        const bool listed =
            rgb_only ? std::binary_search(rgb_colors_.begin(), rgb_colors_.end(),
                                          (std::uint64_t(value.r) << 32) | (std::uint64_t(value.g) << 16) | value.b)
                     : std::binary_search(colors_.begin(), colors_.end(), value);
        return other_ ? !listed : listed;
    }
};

Pixel lower_to_32_bit(Pixel value) {
    return {std::uint16_t((value.r >> 8) * 257u), std::uint16_t((value.g >> 8) * 257u),
            std::uint16_t((value.b >> 8) * 257u), std::uint16_t((value.a >> 8) * 257u)};
}

template <class Function>
void for_each_materialized_pixel(const Raster& raster, std::stop_token stop, Function&& function) {
    std::uint64_t inspected = 0;
    const auto expected_tile_bytes = raster.tile_bytes();
    for (const auto& [position, bytes] : raster.tiles) {
        if (!bytes || bytes->size() != expected_tile_bytes)
            throw std::invalid_argument("Invalid raster tile in plane separation");
        const auto left64 = std::int64_t(position.x) * Raster::tile_side;
        const auto top64 = std::int64_t(position.y) * Raster::tile_side;
        if (left64 < 0 || top64 < 0 || left64 >= raster.width || top64 >= raster.height)
            throw std::invalid_argument("Raster tile coordinate is outside its image");
        const int left = static_cast<int>(left64);
        const int top = static_cast<int>(top64);
        const int right = std::min(raster.width, left + Raster::tile_side);
        const int bottom = std::min(raster.height, top + Raster::tile_side);
        for (int y = top; y < bottom; ++y) {
            for (int x = left; x < right; ++x) {
                if (((++inspected) & 4095u) == 0 && stop.stop_requested())
                    throw Cancelled{};
                function(x, y, raster.pixel(x, y));
            }
        }
    }
    if (stop.stop_requested())
        throw Cancelled{};
}

void validate_settings(const PlaneSplitSettings& settings, bool batch) {
    if (settings.colors.size() > (batch ? 4096 : max_split_colors))
        throw std::invalid_argument("Plane separation supports at most 255 color rows");
    switch (settings.target) {
    case PlaneSplitTarget::MaskCurrent:
    case PlaneSplitTarget::MainLine:
    case PlaneSplitTarget::Color:
        break;
    default:
        throw std::invalid_argument("Unsupported PaintMan PlaneType value");
    }
}

Layer& current_layer(DocumentData& document) {
    if (document.current_layer < 0 || document.current_layer >= static_cast<int>(document.layers.size()))
        throw std::invalid_argument("No current layer for plane separation");
    return document.layers[document.current_layer];
}

void require_editable(Plane& plane, std::string_view role) {
    if (plane.opaque || !plane.raster)
        throw std::invalid_argument(std::string(role) + " raster is unavailable");
    if (!plane.raster->can_edit())
        throw std::invalid_argument(std::string(role) + " requires a 32-bit or 64-bit color raster");
}

Plane* find_plane(Layer& layer, std::uint32_t family) {
    const auto found = std::find_if(layer.planes.begin(), layer.planes.end(),
                                    [family](const Plane& plane) { return plane.family == family; });
    return found == layer.planes.end() ? nullptr : &*found;
}

void filter_plane(Plane& plane, const ColorPredicate& selected, const PlaneSplitSettings& settings,
                  std::stop_token stop, PlaneSplitResult& result, bool batch = false) {
    require_editable(plane, "Current plane");
    const Raster source = *plane.raster;
    const bool rgb_only = plane.family == grad_mainline_plane && source.depth == 32;
    const auto cleared_before = result.cleared_pixels;
    const auto recolored_before = result.recolored_pixels;
    for_each_materialized_pixel(source, stop, [&](int x, int y, Pixel value) {
        if (!selected(value, rgb_only)) {
            const Pixel empty;
            if (value != empty) {
                plane.raster->set_pixel(x, y, empty);
                ++result.cleared_pixels;
            }
            return;
        }
        if (settings.specify_color_enabled && visible_nonwhite(value) && value != settings.specify_color) {
            Pixel replacement = source.depth == 32 ? lower_to_32_bit(settings.specify_color) : settings.specify_color;
            if (rgb_only)
                replacement.a = value.a;
            if (value == replacement)
                return;
            plane.raster->set_pixel(x, y, replacement);
            ++result.recolored_pixels;
        }
    });
    if (result.cleared_pixels != cleared_before || result.recolored_pixels != recolored_before) {
        if (!batch)
            plane.raster->prune_empty();
        plane.pixels_changed = true;
    }
}

void mask_current_layer(Layer& layer, const ColorPredicate& selected, const PlaneSplitSettings& settings,
                        std::stop_token stop, PlaneSplitResult& result, bool batch = false) {
    if (batch ? (layer.family & 0x30000000u) == 0 : (layer.family == 0x21200000u || (layer.family & 0x10000000u) == 0))
        return;
    if (batch)
        for (const auto& plane : layer.planes)
            if ((plane.family & 0x10000000u) && plane.raster) {
                if ((layer.common.depth != 32 && layer.common.depth != 64) || plane.raster->depth != layer.common.depth)
                    throw std::invalid_argument("Batch Mask requires matching32/64 owner and child depth");
            }
    for (auto& plane : layer.planes) {
        if ((plane.family & 0x10000000u) == 0)
            continue;
        filter_plane(plane, selected, settings, stop, result, batch);
    }
}

void move_between_binary_planes(Layer& layer, const ColorPredicate& selected, PlaneSplitTarget target,
                                std::stop_token stop, PlaneSplitResult& result, bool batch = false) {
    const auto destination_category = static_cast<std::uint32_t>(target);
    const auto source_category = destination_category == mainline_category ? color_category : mainline_category;
    Plane* destination = nullptr;
    for (auto& plane : layer.planes) {
        if ((plane.family & plane_category_mask) == destination_category)
            destination = &plane;
    }
    // The original route chooses the last destination and succeeds without a
    // change when either category is missing.
    if (!destination)
        return;
    if (std::ranges::none_of(layer.planes,
                             [&](const Plane& p) { return (p.family & plane_category_mask) == source_category; }))
        return;
    require_editable(*destination, "Destination plane");
    for (auto& source_plane : layer.planes) {
        if ((source_plane.family & plane_category_mask) != source_category)
            continue;
        require_editable(source_plane, "Source plane");
        if (source_plane.raster->width != destination->raster->width ||
            source_plane.raster->height != destination->raster->height ||
            source_plane.raster->depth != destination->raster->depth)
            throw std::invalid_argument("Source and destination plane geometry differs");
        const Raster source = *source_plane.raster;
        const auto before = result.moved_pixels;
        if (batch) {
            // 6A10E0 advances a raw BYTE[4] cursor even on64-bit surfaces.
            // The true source stride still advances each row. Retain this
            // defined half-row behavior for matching32/64 physical layouts.
            const auto stride = std::size_t(256) * (source.depth / 8);
            for (const auto& [key, tile] : source.tiles) {
                if (!tile || tile->size() != source.tile_bytes() || key.x < 0 || key.y < 0 ||
                    std::int64_t(key.x) * 256 >= source.width || std::int64_t(key.y) * 256 >= source.height)
                    throw std::invalid_argument("Invalid Batch Split source tile");
                const int width = std::min(256, source.width - key.x * 256),
                          height = std::min(256, source.height - key.y * 256);
                for (int y = 0; y < height; ++y) {
                    if (stop.stop_requested())
                        throw Cancelled{};
                    for (int x = 0; x < width; ++x) {
                        const auto at = std::size_t(y) * stride + std::size_t(x) * 4;
                        const auto* raw = tile->data() + at;
                        if (!raw[3] || (raw[0] == 255 && raw[1] == 255 && raw[2] == 255))
                            continue;
                        const auto value = Pixel::rgba8(raw[2], raw[1], raw[0], raw[3]);
                        if (!selected(value))
                            continue;
                        auto& out = *destination->raster;
                        auto target = out.tiles.find(key);
                        if (target == out.tiles.end()) {
                            selection_detail::store_raw_pixel(out, key.x * 256, key.y * 256,
                                                              selection_detail::clear_word(out.depth));
                            target = out.tiles.find(key);
                        }
                        if (!target->second || target->second->size() != out.tile_bytes())
                            throw std::invalid_argument("Invalid Batch Split destination tile");
                        if (target->second.use_count() != 1)
                            target->second = std::make_shared<Bytes>(*target->second);
                        std::copy_n(raw, 4, target->second->begin() + at);
                        auto& backing = source_plane.raster->tiles.at(key);
                        if (backing.use_count() != 1)
                            backing = std::make_shared<Bytes>(*backing);
                        std::fill_n(backing->begin() + at, 3, 255);
                        (*backing)[at + 3] = 0;
                        ++result.moved_pixels;
                    }
                }
            }
            if (result.moved_pixels != before) {
                source_plane.pixels_changed = true;
                source_plane.raster_modified = true;
                destination->pixels_changed = true;
                destination->raster_modified = true;
            }
            continue;
        }
        for_each_materialized_pixel(source, stop, [&](int x, int y, Pixel value) {
            if (!visible_nonwhite(value) || !selected(value))
                return;
            destination->raster->set_pixel(x, y, value);
            source_plane.raster->set_pixel(x, y, Pixel{});
            ++result.moved_pixels;
        });
        if (result.moved_pixels != before) {
            source_plane.raster->prune_empty();
            source_plane.pixels_changed = true;
            destination->pixels_changed = true;
        }
    }
    if (result.moved_pixels && !batch) {
        destination->raster->prune_empty();
    }
}

Plane fresh_split_plane(const Plane& source, std::uint32_t family, std::string_view name) {
    Plane result;
    result.family = family;
    result.common = source.common;
    result.common.runtime_identity = next_element_identity();
    result.common.name = encode_cp936(name);
    result.common.opacity_mode = 5;
    result.raster.emplace(source.raster->width, source.raster->height, source.raster->depth, source.raster->resolution);
    result.pixels_changed = true;
    return result;
}

void send_to_plane(Layer& layer, const ColorPredicate& selected, PlaneSplitTarget target, std::stop_token stop,
                   PlaneSplitResult& result, bool batch = false) {
    // The vector-family branch is intentionally a handled no-op for nonzero
    // PlaneType; its separate metadata worker exists only for masking mode.
    if ((layer.family & 0x10000000u) == 0)
        return;
    move_between_binary_planes(layer, selected, target, stop, result, batch);
}

}  // namespace

PlaneSplitSettings default_plane_split_settings() {
    PlaneSplitSettings settings;
    settings.colors.resize(7);
    return settings;
}

std::uint64_t pack_plane_split_pff_color(Pixel color) {
    return (std::uint64_t(color.a) << 48) | (std::uint64_t(color.b) << 32) | (std::uint64_t(color.g) << 16) | color.r;
}

Pixel unpack_plane_split_pff_color(std::uint64_t value) {
    return {std::uint16_t(value), std::uint16_t(value >> 16), std::uint16_t(value >> 32), std::uint16_t(value >> 48)};
}

bool plane_split_color_can_enable(Pixel color) {
    return visible_nonwhite(color);
}

PlaneSplitResult split_document(DocumentData& document, const PlaneSplitSettings& settings, std::stop_token stop,
                                bool batch, std::array<std::uint64_t, 2>* cumulative) {
    PlaneSplitResult result;
    if (stop.stop_requested()) {
        result.cancelled = true;
        return result;
    }
    try {
        validate_settings(settings, batch);
        if (document.unrestored_external_content)
            throw std::invalid_argument("Cannot separate a document with unrestored external content");
        std::array<std::uint64_t, 2> local{};
        auto& costs = cumulative ? *cumulative : local;
        if (batch) {
            modal_detail::data_charge(document, costs[0], false);
            const auto& source = current_layer(document);
            for (const auto& p : source.planes)
                if (p.raster) {
                    const auto& r = *p.raster;
                    modal_detail::charge(costs[0], r.tiles.size() * (r.tile_bytes() + 128) * 2, modal_detail::max_bytes,
                                         "Batch Split cumulative raster storage overflow");
                    std::uint64_t samples{};
                    for (const auto& [key, tile] : r.tiles) {
                        (void)tile;
                        const auto x = std::int64_t(key.x) * 256, y = std::int64_t(key.y) * 256;
                        if (x < 0 || y < 0 || x >= r.width || y >= r.height)
                            throw std::invalid_argument("Invalid Batch Split tile coordinates");
                        samples += std::uint64_t(std::min<std::int64_t>(256, r.width - x)) *
                                   std::min<std::int64_t>(256, r.height - y);
                    }
                    const auto visits = samples * (2 + std::bit_width(settings.colors.size()));
                    modal_detail::charge(costs[1], visits, modal_detail::max_work,
                                         "Batch Split cumulative raster work overflow");
                }
        }
        DocumentData candidate = document;
        auto& layer = current_layer(candidate);
        if (layer.opaque)
            return result;
        const ColorPredicate selected(settings);
        if (settings.target == PlaneSplitTarget::MaskCurrent) {
            mask_current_layer(layer, selected, settings, stop, result, batch);
            if (batch && layer.family == 0x21200000u)
                result.changed = batch_columns_detail::split_vector(layer, settings, stop, &costs);
        } else
            send_to_plane(layer, selected, settings.target, stop, result, batch);
        if (stop.stop_requested())
            throw Cancelled{};
        result.changed = result.changed || result.topology_changed || result.moved_pixels || result.cleared_pixels ||
                         result.recolored_pixels;
        if (result.changed)
            document = std::move(candidate);
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
    } catch (const std::exception& error) {
        result = {};
        result.handled = false;
        result.error = error.what();
    }
    return result;
}

PlaneSplitResult prepare_binary_color_layer(DocumentData& document, std::stop_token stop) {
    PlaneSplitResult result;
    if (stop.stop_requested()) {
        result.cancelled = true;
        return result;
    }
    try {
        if (document.unrestored_external_content)
            throw std::invalid_argument("Cannot convert a document with unrestored external content");
        DocumentData candidate = document;
        auto& layer = current_layer(candidate);
        if (layer.opaque)
            throw std::invalid_argument("The current layer type cannot be converted safely");
        if (layer.family == binary_color_layer && find_plane(layer, raster_color_plane) &&
            find_plane(layer, binary_mainline_plane))
            return result;
        if (layer.family != ordinary_raster_layer || layer.planes.size() != 1 ||
            layer.planes.front().family != ordinary_raster_plane)
            throw std::invalid_argument("Binary-color preparation requires an ordinary flat raster layer");
        auto& source = layer.planes.front();
        require_editable(source, "Flat source plane");
        if (stop.stop_requested())
            throw Cancelled{};

        Plane color = source;
        color.family = raster_color_plane;
        color.common.name = encode_cp936("彩色平面");
        color.common.opacity_mode = 5;
        color.opaque = false;
        color.opaque_record.clear();

        auto mainline = fresh_split_plane(source, binary_mainline_plane, "主线平面");
        layer.family = binary_color_layer;
        const auto converted_suffix = encode_cp936("的转换");
        layer.common.name.insert(layer.common.name.end(), converted_suffix.begin(), converted_suffix.end());
        layer.specific.clear();
        layer.plane_suffix.clear();
        layer.current_plane = 0;
        layer.planes.clear();
        layer.planes.push_back(std::move(color));
        layer.planes.push_back(std::move(mainline));
        if (stop.stop_requested())
            throw Cancelled{};

        result.topology_changed = true;
        result.changed = true;
        document = std::move(candidate);
    } catch (const Cancelled&) {
        result = {};
        result.cancelled = true;
    } catch (const std::exception& error) {
        result = {};
        result.handled = false;
        result.error = error.what();
    }
    return result;
}

}  // namespace retas
