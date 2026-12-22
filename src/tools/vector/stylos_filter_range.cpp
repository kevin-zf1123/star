#include "retas/capacity.hpp"
#include "stylos_filter_range.hpp"
#include "vector_eraser_group.hpp"
#include "../../vector/edit/vector_graph_edit.hpp"
#include "../../vector/vector_native_mask_scope.hpp"

namespace retas::stylos_filter_detail {
using namespace vector_graph_detail;

bool is_drawing(const DocumentData& data) {
    const auto i = std::size_t(data.current_layer);
    return data.dga && i < data.layers.size() && drawing_owner(data.layers[i]);
}

bool Range::prepare(const Document& doc, const CommonElement& carrier, Rect gesture_bounds, const BinaryMask* mask,
                    const std::optional<RasterSelection>& selected, std::stop_token stop) {
    const auto& owner = doc.data.layers.at(std::size_t(doc.data.current_layer)).common;
    input = mask;
    bounds = gesture_bounds;
    if (bounds.width <= 0 || bounds.height <= 0)
        return false;
    if (mask && (mask->width() <= 0 || mask->height() <= 0 || mask->width() > retas::capacity::extent ||
                 mask->height() > retas::capacity::extent ||
                 std::uint64_t(mask->width()) * mask->height() > retas::capacity::counter))
        throw std::invalid_argument("Invalid Stylos filter range mask");
    const auto& selection = doc.region_selection;
    const auto reserve_mask = [&](int width, int height) {
        if (width <= 0 || height <= 0 || width > retas::capacity::extent || height > retas::capacity::extent ||
            std::uint64_t(width) * height > retas::capacity::pixels)
            throw std::length_error("Stylos filter range selection carrier exceeds limits");
        const auto words = ((std::uint64_t(width) + 31) / 32) * height;
        charge(storage, sizeof(BinaryMask) + words * 4 + std::uint64_t((width + 255) / 256) * ((height + 255) / 256),
               vector_material_detail::max_bytes, "Stylos filter range mask storage limit");
        Budget{work, stop}.charge(words);
    };
    if (selected) {
        const auto area = selected->extent(bounds);
        if (area.width <= 0 || area.height <= 0)
            return false;
        if (std::uint64_t(owner.width) * owner.height > retas::capacity::pixels ||
            std::uint64_t(area.width) * area.height > retas::capacity::pixels)
            throw std::length_error("Stylos filter range selection mask exceeds the editing budget");
        reserve_mask(owner.width, owner.height);
        Budget{work, stop}.charge(std::uint64_t(area.width) * area.height);
        intersection.emplace(owner.width, owner.height);
        for (std::int64_t y = std::max(0, area.y);
             y < std::min<std::int64_t>(owner.height, std::int64_t(area.y) + area.height); ++y) {
            if (stop.stop_requested())
                throw std::runtime_error("Stylos filter range cancelled");
            for (std::int64_t x = std::max(0, area.x);
                 x < std::min<std::int64_t>(owner.width, std::int64_t(area.x) + area.width); ++x)
                if (selected->contains(int(x), int(y)) && (!mask || mask->test(int(x), int(y))))
                    intersection->set(int(x), int(y));
        }
    } else if (selection.state != SelectionLayerState::Cleared && selection.state != SelectionLayerState::FullPlane) {
        if (selection.state != SelectionLayerState::Rectangle && !selection.mask)
            throw std::invalid_argument("Stylos filter range selection needs its bitmap backing");
        const auto size = selection_carrier_size(selection, doc.data.base.width(), doc.data.base.height());
        const std::int64_t dx = std::int64_t(selection.origin[0]) - owner.x,
                           dy = std::int64_t(selection.origin[1]) - owner.y;
        const auto left = std::max<std::int64_t>(bounds.x, std::int64_t(selection.bounds.x) + dx);
        const auto top = std::max<std::int64_t>(bounds.y, std::int64_t(selection.bounds.y) + dy);
        const auto right = std::min<std::int64_t>(std::int64_t(bounds.x) + bounds.width,
                                                  std::int64_t(selection.bounds.x) + dx + selection.bounds.width);
        const auto bottom = std::min<std::int64_t>(std::int64_t(bounds.y) + bounds.height,
                                                   std::int64_t(selection.bounds.y) + dy + selection.bounds.height);
        if (right <= left || bottom <= top)
            return false;
        const vector_probe_detail::Budget budget{work, stop};
        if (mask) {
            const double selection_dpi = selection_carrier_dpi(selection, doc.data.base.dpi);
            if (carrier.resolution < selection_dpi)
                return false;
            reserve_mask(mask->width(), mask->height());
            intersection = *mask;
            if (!vector_eraser_detail::cleanup_region_selection(*intersection, selection, size, owner, bounds, 1,
                                                                budget, carrier.resolution, selection_dpi))
                return false;
        } else {
            reserve_mask(carrier.width, carrier.height);
            intersection.emplace(carrier.width, carrier.height);
            const int x0 = int(std::clamp<std::int64_t>(left, 0, carrier.width)),
                      y0 = int(std::clamp<std::int64_t>(top, 0, carrier.height));
            const int x1 = int(std::clamp<std::int64_t>(right, 0, carrier.width)),
                      y1 = int(std::clamp<std::int64_t>(bottom, 0, carrier.height));
            budget.charge(std::uint64_t(x1 - x0) * (y1 - y0));
            for (int y = y0; y < y1; ++y) {
                budget.charge();
                for (int x = x0; x < x1; ++x) {
                    const int sx = integer(std::int64_t(x) - dx), sy = integer(std::int64_t(y) - dy);
                    if (selection.mask ? selection.mask->test(sx, sy) : selection.bounds.contains(sx, sy))
                        intersection->set(x, y);
                }
            }
            bounds = intersection->extent({x0, y0, x1 - x0, y1 - y0});
            if (bounds.width <= 0 || bounds.height <= 0)
                return false;
        }
    }
    return true;
}

vector_probe_detail::Scope Range::bind(const CommonElement& owner, const CommonElement& carrier, Tool tool,
                                       std::stop_token stop) {
    if (const auto* mask = bitmap()) {
        const double scale = binary64(binary64(owner.resolution / carrier.resolution) * 16);
        const auto offset = tool != Tool::Smooth
                                ? vector_menu_scope_detail::mask_origin(
                                      {std::int64_t(carrier.x) - owner.x, std::int64_t(carrier.y) - owner.y}, scale)
                                : std::array<int, 2>{};
        return vector_menu_scope_detail::mask(*mask, offset, bounds, {work, stop}, scale, carrier.resolution);
    }
    const auto raw = [](std::int64_t x) { return integer(double(x) * 16); };
    // LVOL translates even its rectangle input before converting it to child units.
    const auto x = std::int64_t(bounds.x) + (tool == Tool::Width ? std::int64_t(carrier.x) - owner.x : 0);
    const auto y = std::int64_t(bounds.y) + (tool == Tool::Width ? std::int64_t(carrier.y) - owner.y : 0);
    return Scope::rectangle({raw(x), raw(y), raw(x + bounds.width), raw(y + bounds.height)});
}
}  // namespace retas::stylos_filter_detail
