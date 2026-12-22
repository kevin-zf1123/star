#pragma once
#include "archive.hpp"
#include <compare>
#include <map>
#include <memory>

namespace retas {
struct Pixel {
    std::uint16_t r{65535}, g{65535}, b{65535}, a{};
    auto operator<=>(const Pixel&) const = default;
    static Pixel rgba8(unsigned r, unsigned g, unsigned b, unsigned a = 255) {
        return {std::uint16_t(r * 257), std::uint16_t(g * 257), std::uint16_t(b * 257), std::uint16_t(a * 257)};
    }
};
struct TileCoord {
    int x{}, y{};
    auto operator<=>(const TileCoord&) const = default;
};
namespace storage_detail {
struct TileReader;
}

// A tile can retain a previously validated native deflate stream. Copies
// share its contents, including the first published mutable byte buffer.
// Byte access keeps the usual COW obligation for raster editors.
class RasterTile {
    struct Packed;
    std::shared_ptr<Bytes> bytes_;
    std::shared_ptr<Packed> packed_;
    friend class Raster;
    bool planar_pixel(int x, int y, int depth, Pixel&) const;
    void put_planar(int x, int y, int width, int height, int depth, Pixel color);
    void ensure_planar(int width, int height, int depth);
    friend struct storage_detail::TileReader;
    RasterTile(std::span<const std::uint8_t> encoded, std::size_t size);
    const std::shared_ptr<Bytes>& expand() const;
    const std::shared_ptr<Bytes>& data() const { return packed_ ? expand() : bytes_; }

public:
    RasterTile() = default;
    RasterTile(std::nullptr_t) noexcept {}
    RasterTile(std::shared_ptr<Bytes> pixels) noexcept : bytes_(std::move(pixels)) {}
    void reset() noexcept {
        bytes_.reset();
        packed_.reset();
    }
    explicit operator bool() const noexcept { return packed_ || bytes_; }
    operator std::shared_ptr<Bytes>() const { return data(); }
    operator std::shared_ptr<const Bytes>() const { return data(); }
    Bytes* get() const { return data().get(); }
    Bytes& operator*() const { return *data(); }
    Bytes* operator->() const { return get(); }
    long use_count() const noexcept;
    bool operator==(const RasterTile&) const noexcept;
    // Borrow a native block for a read-only codec operation. A planar tile
    // creates a private interleaved view without pinning it on the live image.
    std::shared_ptr<const Bytes> native_block() const;
    std::size_t byte_size() const noexcept;
    // The view borrows this tile. Empty after the buffer has been exposed.
    // A caller may have edited
    // arbitrary bytes including invisible colour and off-page padding.
    std::span<const std::uint8_t> encoded() const noexcept;
    // Copy compressed pixels into a private buffer for a write or an
    // in-process render without expanding the original snapshot.
    void detach();
};
struct ColorRead8 {
    const std::uint8_t *r{}, *g{}, *b{}, *a{};
    int count{}, stride{};
    Pixel at(int i) const {
        if (!r)
            return {};
        const int offset = i * stride;
        return Pixel::rgba8(r[offset], g[offset], b[offset], a[offset]);
    }
};
struct ColorRow8 {
    std::uint8_t *r{}, *g{}, *b{}, *a{};
    int count{};
};
class Raster {
public:
    static constexpr int tile_side = 256;
    int width{}, height{}, depth{32};
    double resolution{144.0};
    std::uint8_t color_order{3};
    std::map<TileCoord, RasterTile> tiles;
    Raster() = default;
    Raster(int width, int height, int depth = 32, double dpi = 144.0);
    std::size_t tile_bytes() const;
    bool can_edit() const { return (depth == 32 || depth == 64) && color_order == 3; }
    bool contains(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
    Pixel pixel(int x, int y) const;
    void set_pixel(int x, int y, Pixel color);
    // Borrow the contiguous, writable part of one planar row. Valid only
    // until the next raster mutation or snapshot. The caller owns the edit.
    ColorRead8 read_row8(int x, int y) const;
    ColorRow8 writable_row8(int x, int y);
    void blend_pixel(int x, int y, Pixel color, std::uint16_t coverage = 65535);
    void erase_pixel(int x, int y, std::uint16_t coverage = 65535);
    bool same_pixels(const Raster& other) const;
    void prune_empty();
    // Native canonical-save Optimize. Tests logical samples only, preserves
    // survivor padding, and deletes whole tiles without rewriting backing.
    // High-depth unmodeled color orders are preserved without reinterpretation.
    // Returns whether tile topology changed. Callers serialize backing mutation.
    bool optimize_storage();
};
Pixel over(Pixel destination, Pixel source, std::uint16_t opacity = 65535);
Raster decode_offscreen(Reader& parent);
// Pure canonical host-save encoding, including native logical Optimize.
// This is not the DLL's raw Write-without-Optimize export.
Bytes encode_offscreen(const Raster& image, int compression_level = 6);
}  // namespace retas
