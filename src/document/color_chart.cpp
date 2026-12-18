#include "retas/color_chart.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <stdexcept>

namespace retas {
namespace {

std::size_t linear_index(ColorChartPosition position) {
    if (position.page >= color_chart_page_count ||
        position.item >= color_chart_items_per_page)
        throw std::out_of_range("Color Chart item position is out of range");
    return position.page * color_chart_items_per_page + position.item;
}

ColorChartPosition position_from_linear(std::size_t index) {
    if (index >= color_chart_item_count)
        throw std::out_of_range("Color Chart item position is out of range");
    return {index / color_chart_items_per_page,
            index % color_chart_items_per_page};
}

std::uint32_t legacy_argb(Pixel color) {
    return (std::uint32_t(color.a >> 8) << 24) |
           (std::uint32_t(color.r >> 8) << 16) |
           (std::uint32_t(color.g >> 8) << 8) |
           std::uint32_t(color.b >> 8);
}

std::optional<ColorChartDocument> extract_raster(const Raster& raster) {
    std::vector<TileCoord> tiles;
    tiles.reserve(raster.tiles.size());
    for (const auto& [position, bytes] : raster.tiles) {
        if (!bytes || bytes->size() != raster.tile_bytes())
            throw std::invalid_argument("Invalid raster tile in Color Chart extraction");
        tiles.push_back(position);
    }
    std::sort(tiles.begin(), tiles.end(), [](TileCoord left, TileCoord right) {
        return left.y != right.y ? left.y < right.y : left.x < right.x;
    });

    std::map<std::uint32_t, Pixel> colors;
    bool full = false;
    for (const auto tile : tiles) {
        const auto wide_left = std::int64_t(tile.x) * Raster::tile_side;
        const auto wide_top = std::int64_t(tile.y) * Raster::tile_side;
        if (wide_left < 0 || wide_top < 0 || wide_left >= raster.width ||
            wide_top >= raster.height)
            continue;
        const int left = static_cast<int>(wide_left);
        const int top = static_cast<int>(wide_top);
        const int right = std::min(raster.width, left + Raster::tile_side);
        const int bottom = std::min(raster.height, top + Raster::tile_side);
        for (int y = top; y < bottom && !full; ++y) {
            for (int x = left; x < right; ++x) {
                const auto source = raster.pixel(x, y);
                if (!(source.a >> 8)) continue;
                const auto color = Pixel::rgba8(source.r >> 8, source.g >> 8,
                                                source.b >> 8, source.a >> 8);
                colors.try_emplace(legacy_argb(color), color);
                if (colors.size() == color_chart_item_count) {
                    full = true;
                    break;
                }
            }
        }
        if (full) break;
    }
    if (colors.empty()) return std::nullopt;

    ColorChartDocument chart;
    std::size_t index = 0;
    for (const auto& [key, color] : colors) {
        static_cast<void>(key);
        chart.data.at(position_from_linear(index++)).color = color;
    }
    chart.mark_extracted();
    return chart;
}

} // namespace

ColorChartDocument::ColorChartDocument(ColorChartData initial)
    : data(std::move(initial)) {
    if (data.original && data.original_format) {
        exact_baseline_ = data;
        exact_baseline_->original.reset();
        exact_baseline_->original_format.reset();
    }
}

ColorChartItem& ColorChartData::at(ColorChartPosition position) {
    linear_index(position);
    return pages[position.page][position.item];
}

const ColorChartItem& ColorChartData::at(ColorChartPosition position) const {
    linear_index(position);
    return pages[position.page][position.item];
}

bool ColorChartDocument::can_save_exact(ColorChartFormat format) const {
    return data.original && data.original_format &&
           *data.original_format == format && exact_baseline_ &&
           (format == ColorChartFormat::Ccf || data.mode == exact_baseline_->mode) &&
           data.pages == exact_baseline_->pages;
}

void ColorChartDocument::apply(const Change& change, bool after) {
    // Prepare every name allocation before changing the first live item.
    auto values = after ? change.after : change.before;
    static_assert(std::is_nothrow_swappable_v<ColorChartItem>);
    for (std::size_t index = 0; index < change.positions.size(); ++index)
        std::swap(data.at(change.positions[index]), values[index]);
}

bool ColorChartDocument::commit(std::vector<ColorChartPosition> positions,
                                std::vector<ColorChartItem> values,
                                std::string label, bool include_equal) {
    if (positions.size() != values.size())
        throw std::invalid_argument("Color Chart change has mismatched positions and values");
    if (positions.empty()) return false;

    std::vector<bool> seen(color_chart_item_count);
    Change change;
    change.label = std::move(label);
    change.positions.reserve(positions.size());
    change.before.reserve(positions.size());
    change.after.reserve(positions.size());
    for (std::size_t index = 0; index < positions.size(); ++index) {
        const auto flat = linear_index(positions[index]);
        if (seen[flat])
            throw std::invalid_argument("Color Chart change contains a duplicate item");
        seen[flat] = true;
        const auto& before = data.at(positions[index]);
        if (!include_equal && before == values[index]) continue;
        change.positions.push_back(positions[index]);
        change.before.push_back(before);
        change.after.push_back(std::move(values[index]));
    }
    if (change.positions.empty()) return false;
    if (modified_count_ == std::numeric_limits<std::uint32_t>::max())
        throw std::overflow_error("Color Chart modified counter overflow");

    undo_.reserve(undo_.size() + 1);
    apply(change, true);
    undo_.push_back(std::move(change));
    if (undo_.size() > history_limit_) undo_.erase(undo_.begin());
    redo_.clear();
    ++modified_count_;
    ++state_generation_;
    return true;
}

bool ColorChartDocument::set_item(ColorChartPosition position, ColorChartItem item,
                                  std::string label) {
    return commit({position}, {std::move(item)}, std::move(label));
}

bool ColorChartDocument::set_color(ColorChartPosition position, Pixel color,
                                   std::string label) {
    auto item = data.at(position);
    item.color = color;
    return set_item(position, std::move(item), std::move(label));
}

bool ColorChartDocument::rename(ColorChartPosition position, Bytes name,
                                std::string label) {
    auto item = data.at(position);
    item.name = std::move(name);
    return set_item(position, std::move(item), std::move(label));
}

bool ColorChartDocument::copy_current_color(ColorChartPosition position, Pixel color,
                                           std::string label) {
    auto item = data.at(position);
    if (data.mode & 4) return false;
    item.color = color;
    return commit({position}, {std::move(item)}, std::move(label), true);
}

std::vector<ColorChartItem> ColorChartDocument::copy_items(
    std::span<const ColorChartPosition> positions) const {
    std::vector<ColorChartItem> result;
    result.reserve(positions.size());
    for (const auto position : positions) result.push_back(data.at(position));
    return result;
}

std::vector<ColorChartItem> ColorChartDocument::copy_items(
    ColorChartPosition first, std::size_t count) const {
    const auto start = linear_index(first);
    if (count > color_chart_item_count - start)
        throw std::out_of_range("Color Chart copy extends beyond the document");
    std::vector<ColorChartItem> result;
    result.reserve(count);
    for (std::size_t index = 0; index < count; ++index)
        result.push_back(data.at(position_from_linear(start + index)));
    return result;
}

bool ColorChartDocument::paste_items(ColorChartPosition first,
                                     std::span<const ColorChartItem> items,
                                     std::string label) {
    const auto start = linear_index(first);
    if (items.size() > color_chart_item_count - start)
        throw std::out_of_range("Color Chart paste extends beyond the document");
    std::vector<ColorChartPosition> positions;
    positions.reserve(items.size());
    for (std::size_t index = 0; index < items.size(); ++index)
        positions.push_back(position_from_linear(start + index));
    return commit(std::move(positions),
                  std::vector<ColorChartItem>(items.begin(), items.end()),
                  std::move(label));
}

void ColorChartDocument::set_history_limit(std::size_t count) {
    if (count > undo_.max_size()) throw std::invalid_argument("Chart history exceeds container capacity");
    if (count == history_limit_) return;
    history_limit_ = count;
    undo_.clear();
    redo_.clear();
}

void ColorChartDocument::undo() {
    if (undo_.empty()) return;
    redo_.reserve(redo_.size() + 1);
    apply(undo_.back(), false);
    redo_.push_back(std::move(undo_.back()));
    undo_.pop_back();
    if (modified_count_) --modified_count_;
    ++state_generation_;
}

void ColorChartDocument::redo() {
    if (redo_.empty()) return;
    if (modified_count_ == std::numeric_limits<std::uint32_t>::max())
        throw std::overflow_error("Color Chart modified counter overflow");
    undo_.reserve(undo_.size() + 1);
    apply(redo_.back(), true);
    undo_.push_back(std::move(redo_.back()));
    redo_.pop_back();
    ++modified_count_;
    ++state_generation_;
}

bool ColorChartDocument::set_large_view(bool large) {
    auto next = data.mode;
    if (large) {
        if (next & 2) next = std::uint16_t((next & ~2u) | 1u);
    } else if (next & 1) {
        next = std::uint16_t((next & ~1u) | 2u);
    }
    if (next == data.mode) return false;
    data.mode = next;
    ++state_generation_;
    return true;
}

void ColorChartDocument::mark_extracted() {
    undo_.clear();
    redo_.clear();
    exact_baseline_.reset();
    data.original.reset();
    data.original_format.reset();
    modified_count_ = 1;
    ++state_generation_;
}

std::optional<ColorChartDocument> extract_color_chart(const Raster& raster) {
    return extract_raster(raster);
}

std::optional<ColorChartDocument> extract_color_chart(const DocumentData& document) {
    return extract_raster(document.composite());
}

} // namespace retas
