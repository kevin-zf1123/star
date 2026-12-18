#include "edge_window.hpp"
#include <algorithm>
#include <stdexcept>
#include <limits>

namespace retas::brush::plot {
namespace {
using Wide = std::int64_t;
Wide square(int value) {
    return Wide(value) * value;
}

// For a column, a transparent source in row j at horizontal distance d
// offers d²+(y-j)². Find the first integral y for which the new source
// wins. Division truncates towards zero for negative numerators.
Wide takeover(int i, Wide left, int j, Wide right) {
    const auto n = right + square(j) - left - square(i);
    const auto d = 2 * Wide(j - i);
    return n / d + (n % d > 0);
}

// The front of a decreasing queue is the peak in the moving window.
// Every input enters and leaves the queue at most once per direction.
void maxima(std::vector<int>& queue, int size, int begin, int count, int radius, auto read, auto write) {
    int front = 0, back = 0, next = 0;
    for (int i = 0; i < count; ++i) {
        const auto center = begin + i;
        const auto end = std::min<Wide>(size, Wide(center) + radius + 1);
        while (front < back && queue[front] < center - radius)
            ++front;
        while (next < end) {
            const auto value = read(next);
            while (front < back && read(queue[back - 1]) <= value)
                --back;
            queue[back++] = next++;
        }
        write(i, read(queue[front]));
    }
}
} // namespace
void EdgeWindow::build(const MaterialSurface& plane, Rect area, const Raster& base, int radius) {
    if (area.width < 1 || area.height < 1 || area.x < 0 || area.y < 0 || area.width > base.width - area.x ||
        area.height > base.height - area.y || radius < 0 || radius == std::numeric_limits<int>::max())
        throw std::invalid_argument("Invalid watercolour edge window");
    area_ = area;
    const auto left = std::max(0, area.x - radius), top = std::max(0, area.y - radius);
    const auto right = int(std::min<Wide>(base.width, Wide(area.x) + area.width + radius));
    const auto bottom = int(std::min<Wide>(base.height, Wide(area.y) + area.height + radius));
    const auto nx = right - left, ny = bottom - top;
    const auto x0 = area.x - left, y0 = area.y - top;
    const auto none = radius + 1;
    const auto limit = square(none);
    rows_.resize(std::size_t(area.width) * ny);
    output_.resize(std::size_t(area.width) * area.height);
    values_.resize(nx);
    queue_.resize(std::max(nx, ny));
    for (int y = 0; y < ny; ++y) {
        auto* row = rows_.data() + std::size_t(y) * area.width;
        int distance = none;
        for (int x = 0; x < nx; ++x) {
            values_[x] = plane.at(left + x, top + y).coverage;
            if (!values_[x])
                distance = 0;
            else if (distance < none)
                ++distance;
            if (x >= x0 && x - x0 < area.width)
                row[x - x0].distance = distance;
        }
        distance = none;
        for (int x = nx; x-- > x0;) {
            if (!values_[x])
                distance = 0;
            else if (distance < none)
                ++distance;
            if (x - x0 < area.width) {
                auto& out = row[x - x0].distance;
                out = std::min(out, distance);
            }
        }
        maxima(
            queue_,
            nx,
            x0,
            area.width,
            radius,
            [&](int i) { return values_[i]; },
            [row](int x, int v) { row[x].maximum = v; });
    }
    for (int x = 0; x < area.width; ++x) {
        auto row = [&](int y) { return rows_[std::size_t(y) * area.width + x]; };
        auto result = [&](int y) -> EdgeSample& { return output_[std::size_t(y) * area.width + x]; };
        maxima(
            queue_,
            ny,
            y0,
            area.height,
            radius,
            [&](int i) { return row(i).maximum; },
            [&](int y, int v) { result(y).maximum = v; });
        sites_.clear();
        for (int y = 0; y < ny; ++y) {
            const auto offset = square(row(y).distance);
            if (offset >= limit)
                continue;
            Wide first{};
            while (!sites_.empty()) {
                const auto& prior = sites_.back();
                first = takeover(prior.row, prior.offset, y, offset);
                if (first > prior.first)
                    break;
                sites_.pop_back();
            }
            // Negative y is outside the image, so an earlier takeover
            // discards the previous site even at the first output row.
            sites_.push_back({y, offset, sites_.empty() ? 0 : first});
        }
        std::size_t current{};
        for (int j = 0; j < area.height; ++j) {
            const int y = y0 + j;
            while (current + 1 < sites_.size() && sites_[current + 1].first <= y)
                ++current;
            // Outside the square, every distance is at least (radius+1)².
            // The cap therefore also clips the unbounded vertical transform.
            result(j).distance2 =
                sites_.empty() ? limit : std::min(limit, sites_[current].offset + square(sites_[current].row - y));
        }
    }
}
} // namespace retas::brush::plot
