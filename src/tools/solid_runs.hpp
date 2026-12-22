#pragma once
#include "retas/raster.hpp"
#include "../canvas/process.hpp"
#include <stdexcept>
#include <algorithm>

namespace retas::solid_runs {
// The plane is immutable until the fill is committed. Keep the last row
// fragment borrowed across adjacent tests, including right-to-left visits.
struct Read {
    ColorRead8 row{};
    int y{-1}, start{};
    Pixel sample(const Raster& source, int x, int v) {
        if (v != y || x < start || x >= start + row.count) {
            start = x - x % canvas::work_edge;
            row = source.read_row8(start, v);
            y = v;
        }
        return row.at(x - start);
    }
};

// Input colour has already been quantized by the calling tool. In particular,
// native buckets truncate channels while a full-coverage ink rounds them.
// Never touch an unchanged row fragment or detach its undo storage.
template <class Changed>
void store(Raster& dest, const Raster& source, Pixel paint, int y, int left, int right, Changed changed) {
    while (left < right) {
        const auto in = source.read_row8(left, y);
        const int size = std::min(right - left, in.count);
        int first = size, last = -1, count = 0;
        if (!in.r) {
            if (paint != Pixel{}) {
                first = 0;
                last = size - 1;
                count = size;
            }
        } else {
            for (int i = 0; i < size; ++i)
                if (in.at(i) != paint) {
                    if (!count)
                        first = i;
                    last = i;
                    ++count;
                }
        }
        if (count) {
            const auto row = dest.writable_row8(left + first, y);
            const int n = last + 1 - first;
            if (n > row.count)
                throw std::logic_error("Different raster grids in solid fill");
            std::fill_n(row.r, n, paint.r / 257);
            std::fill_n(row.g, n, paint.g / 257);
            std::fill_n(row.b, n, paint.b / 257);
            std::fill_n(row.a, n, paint.a / 257);
            changed(left + first, left + last, count);
        }
        left += size;
    }
}
}  // namespace retas::solid_runs
