#pragma once
#include "retas/raster.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <new>
#include <stdexcept>
#include <type_traits>
#include "process.hpp"

namespace retas::canvas {
inline constexpr int edge = Raster::tile_side;
// Independent, page-aligned planes in CHW order. A boundary tile owns just
// its valid pixels. X stride is one sample and the row pitch is its width.
// A tile is one allocation. Individual rows may be unaligned after cropping.
template <class T, unsigned Planes, int Limit = edge> class Tile {
    static_assert(std::is_arithmetic_v<T> && Planes && Planes <= SIZE_MAX / Limit / Limit / sizeof(T));
    int w_, h_;
    std::shared_ptr<std::uint8_t> owner_;
    T* data() { return reinterpret_cast<T*>(owner_.get()); }
    const T* data() const { return reinterpret_cast<const T*>(owner_.get()); }

public:
    Tile(int width, int height) : w_(width), h_(height) {
        if (width < 1 || height < 1 || width > Limit || height > Limit)
            throw std::invalid_argument("Canvas tile extent");
        owner_ = allocate_plane_bytes(bytes());
    }
    Tile(const Tile& t) : Tile(t.w_, t.h_) { std::copy_n(t.data(), count(), data()); }
    Tile(Tile&&) noexcept = default;
    Tile& operator=(Tile&&) noexcept = default;
    Tile& operator=(const Tile&) = delete;
    int width() const { return w_; }
    int height() const { return h_; }
    std::size_t count() const { return std::size_t(w_) * h_ * Planes; }
    std::size_t bytes() const { return count() * sizeof(T); }
    T* row(unsigned c, int y) { return data() + (std::size_t(c) * h_ + y) * w_; }
    const T* row(unsigned c, int y) const { return data() + (std::size_t(c) * h_ + y) * w_; }
};
}  // namespace retas::canvas
