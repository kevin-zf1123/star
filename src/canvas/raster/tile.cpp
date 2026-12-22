#include "retas/raster.hpp"
#include "../planar_tile.hpp"
#include <atomic>
#include <array>
#include <variant>
#include <mutex>
#include <zlib.h>

#ifdef STAR_OBSERVE_RASTER_TILE
void observe_raster_tile(std::size_t native_bytes);
#endif

namespace retas {
namespace {
constexpr int side = Raster::tile_side;
constexpr int step = canvas::work_edge;
static_assert(side % step == 0);
constexpr int across = side / step;
template <class T> struct Surface {
    using Block = canvas::Tile<T, 4, step>;
    int width, height;
    // The imported native block also owns non-logical tail bytes. Newly
    // created color surfaces allocate only the subtiles touched by a tool.
    std::shared_ptr<const Bytes> native;
    std::array<std::shared_ptr<Block>, across * across> blocks{};
    static int index(int x, int y) { return y / step * across + x / step; }
    static T channel(const Bytes& b, int pos, int c) {
        const auto i = (4 * pos + c) * sizeof(T);
        if constexpr (sizeof(T) == 1)
            return b[i];
        else
            return T(unsigned(b[i]) | (unsigned(b[i + 1]) << 8));
    }
    static constexpr std::uint16_t scale = sizeof(T) == 1 ? 257 : 1;
    static constexpr T white = std::numeric_limits<T>::max();
    Pixel read(int x, int y) const {
        auto& t = blocks[index(x, y)];
        if (!t && !native)
            return {};
        auto get = [&](int c) {
            const T value = t ? t->row(c, y % step)[x % step] : channel(*native, y * side + x, c == 3 ? 3 : 2 - c);
            return std::uint16_t(value * scale);
        };
        return {get(0), get(1), get(2), get(3)};
    }
    Block& writable(int x, int y) {
        auto& t = blocks[index(x, y)];
        if (!t) {
            const int x0 = x - x % step, y0 = y - y % step;
            auto result = std::make_shared<Block>(std::min(step, width - x0), std::min(step, height - y0));
            if (!native)
                std::fill_n(result->row(0, 0), result->count() / 4 * 3, white);
            else
                for (int row = 0; row < result->height(); ++row) {
                    auto* red = result->row(0, row);
                    auto* green = result->row(1, row);
                    auto* blue = result->row(2, row);
                    auto* alpha = result->row(3, row);
                    for (int col = 0; col < result->width(); ++col) {
                        auto pos = (row + y0) * side + x0 + col;
                        red[col] = channel(*native, pos, 2);
                        green[col] = channel(*native, pos, 1);
                        blue[col] = channel(*native, pos, 0);
                        alpha[col] = channel(*native, pos, 3);
                    }
                }
            t = std::move(result);
        } else if (t.use_count() > 1)
            t = std::make_shared<Block>(*t);
        return *t;
    }
    void write(int x, int y, Pixel value) {
        auto& t = writable(x, y);
        t.row(0, y % step)[x % step] = T(value.r / scale);
        t.row(1, y % step)[x % step] = T(value.g / scale);
        t.row(2, y % step)[x % step] = T(value.b / scale);
        t.row(3, y % step)[x % step] = T(value.a / scale);
    }
    std::shared_ptr<Bytes> interleave() const {
        auto out =
            native ? std::make_shared<Bytes>(*native) : std::make_shared<Bytes>(side * side * 4 * sizeof(T), 255);
        if (!native)
            for (int i = 0; i < side * side; ++i)
                std::fill_n(out->data() + (4 * i + 3) * sizeof(T), sizeof(T), 0);
        for (int i = 0; i < across * across; ++i) {
            auto& t = blocks[i];
            if (!t)
                continue;
            for (int y = 0; y < t->height(); ++y) {
                auto* dst = out->data() + ((i / across * step + y) * side + i % across * step) * 4 * sizeof(T);
                for (int c = 0; c < 4; ++c) {
                    auto* row = t->row(c == 3 ? 3 : 2 - c, y);
                    for (int x = 0; x < t->width(); ++x) {
                        auto* p = dst + (4 * x + c) * sizeof(T);
                        p[0] = std::uint8_t(row[x]);
                        if constexpr (sizeof(T) == 2)
                            p[1] = std::uint8_t(row[x] >> 8);
                    }
                }
            }
        }
        return out;
    }
};
using Small = Surface<std::uint8_t>;
using Wide = Surface<std::uint16_t>;
using Editing = std::variant<Small, Wide>;
}  // namespace
struct RasterTile::Packed {
    Bytes compressed;
    std::size_t size;
    std::once_flag first_read;
    std::atomic<bool> published{};
    std::shared_ptr<Bytes> pixels;
    std::unique_ptr<Editing> edit;
    explicit Packed(Editing working)
        : size(std::holds_alternative<Small>(working) ? side * side * 4 : side * side * 8),
          edit(std::make_unique<Editing>(std::move(working))) {}
    Packed(std::span<const std::uint8_t> input, std::size_t count)
        : compressed(input.begin(), input.end()), size(count) {}
    std::shared_ptr<Bytes> decode() const {
        if (edit)
            return std::visit([](auto& block) { return block.interleave(); }, *edit);
        auto result = std::make_shared<Bytes>(size);
        uLongf output = size;
        auto consumed = static_cast<uLong>(compressed.size());
        const auto code = uncompress2(result->data(), &output, compressed.data(), &consumed);
        if (code == Z_MEM_ERROR)
            throw std::bad_alloc();
        if (code != Z_OK || output != size || consumed != compressed.size())
            throw std::runtime_error("Invalid in-memory tile");
        return result;
    }
};
RasterTile::RasterTile(std::span<const std::uint8_t> encoded, std::size_t count)
    : packed_(std::make_shared<Packed>(encoded, count)) {
}
const std::shared_ptr<Bytes>& RasterTile::expand() const {
    auto& state = *packed_;
    if (!state.published.load(std::memory_order_acquire)) {
        // Allocation and inflation can re-enter the document through a
        // storage callback. Only the final pointer publication needs a
        // once guard. A competing reader discards its private result.
        const auto hold = packed_;
        auto decoded = hold->decode();
        std::call_once(hold->first_read, [&] {
            hold->pixels = std::move(decoded);
            hold->published.store(true, std::memory_order_release);
        });
        // A reentrant reader may have published the block and written
        // through its mutable handle before the outer decode completed.
        // In that case a snapshot may not silently adopt the new bytes.
        if (packed_ != hold || (decoded && *decoded != *hold->pixels))
            throw std::runtime_error("Raster tile changed during decoding");
    }
    return state.pixels;
}
std::shared_ptr<const Bytes> RasterTile::native_block() const {
    if (packed_ && !packed_->published.load(std::memory_order_acquire))
        return packed_->decode();
    return data();
}
bool RasterTile::planar_pixel(int x, int y, int depth, Pixel& value) const {
    if (!packed_ || !packed_->edit || packed_->published.load(std::memory_order_acquire))
        return false;
    const auto read = [&](auto& edited) {
        if (x >= edited.width || y >= edited.height)
            return false;
        value = edited.read(x, y);
        return true;
    };
    if (depth == 32) {
        if (auto* t = std::get_if<Small>(packed_->edit.get()))
            return read(*t);
    } else if (auto* t = std::get_if<Wide>(packed_->edit.get()))
        return read(*t);
    return false;
}
void RasterTile::ensure_planar(int width, int height, int depth) {
    if (packed_ && packed_->edit && !packed_->published.load(std::memory_order_acquire) &&
        packed_->size == std::size_t(side) * side * (depth / 8) &&
        std::visit([&](auto& s) { return s.width == width && s.height == height; }, *packed_->edit)) {
        if (packed_.use_count() > 1)
            packed_ = std::make_shared<Packed>(*packed_->edit);
        return;
    }
#ifdef STAR_OBSERVE_RASTER_TILE
    observe_raster_tile(std::size_t(side) * side * (depth / 8));
#endif
    auto prior = native_block();
    if (prior && prior->size() != std::size_t(side) * side * (depth / 8))
        throw std::invalid_argument("Invalid color block size");
    // A caller that retains a mutable pointer to the legacy block may keep
    // using it. Detach that buffer before reusing its bytes as a read source.
    if (prior && (bytes_ || (packed_ && packed_->published.load(std::memory_order_acquire))))
        prior = std::make_shared<Bytes>(*prior);
    if (depth == 32)
        packed_ = std::make_shared<Packed>(Small{width, height, std::move(prior)});
    else
        packed_ = std::make_shared<Packed>(Wide{width, height, std::move(prior)});
    bytes_.reset();
}
void RasterTile::put_planar(int x, int y, int width, int height, int depth, Pixel value) {
    // If a legacy editor has borrowed the bytes of a uniquely owned tile,
    // writes keep that reference valid until the next detach.
    if ((bytes_ || (packed_ && packed_->published.load(std::memory_order_acquire))) && use_count() == 1) {
        auto& flat = *data();
        if (flat.size() != std::size_t(side) * side * (depth / 8))
            throw std::invalid_argument("Invalid flat color block");
        auto* dest = flat.data() + std::size_t(y * side + x) * (depth / 8);
        auto write = [&](std::uint16_t v) {
            if (depth == 32)
                *dest++ = std::uint8_t(v / 257);
            else {
                *dest++ = std::uint8_t(v);
                *dest++ = std::uint8_t(v >> 8);
            }
        };
        write(value.b);
        write(value.g);
        write(value.r);
        write(value.a);
        return;
    }
    ensure_planar(width, height, depth);
    if (depth == 32)
        std::get<Small>(*packed_->edit).write(x, y, value);
    else
        std::get<Wide>(*packed_->edit).write(x, y, value);
}
ColorRead8 Raster::read_row8(int x, int y) const {
    if (!contains(x, y) || depth != 32 || color_order != 3)
        throw std::invalid_argument("Invalid color row");
    auto n = std::min(width - x, step - x % step);
    auto it = tiles.find({x / side, y / side});
    const std::uint8_t* raw = nullptr;
    if (it != tiles.end()) {
        const auto& tile = it->second;
        if (!tile || tile.byte_size() != tile_bytes())
            throw std::invalid_argument("Invalid color row storage");
        const auto& state = tile.packed_;
        if (state && state->edit && !state->published.load(std::memory_order_acquire)) {
            const auto& data = std::get<Small>(*state->edit);
            if (x % side + n <= data.width && y % side < data.height) {
                const auto& t = data.blocks[Small::index(x % side, y % side)];
                if (t) {
                    auto row = [&](int c) { return t->row(c, y % step) + x % step; };
                    return {row(0), row(1), row(2), row(3), n, 1};
                }
                if (data.native)
                    raw = data.native->data();
            } else
                raw = tile->data();
        } else
            raw = tile->data();
    }
    if (!raw)
        return {nullptr, nullptr, nullptr, nullptr, n, 0};
    raw += ((y % side) * side + x % side) * 4;
    return {raw + 2, raw + 1, raw, raw + 3, n, 4};
}
ColorRow8 Raster::writable_row8(int x, int y) {
    if (!contains(x, y) || depth != 32 || color_order != 3)
        throw std::invalid_argument("Invalid color row");
    auto& tile = tiles[{x / side, y / side}];
    tile.ensure_planar(std::min(side, width - x + x % side), std::min(side, height - y + y % side), 32);
    auto& cell = std::get<Small>(*tile.packed_->edit).writable(x % side, y % side);
    auto row = [&](int c) { return cell.row(c, y % step) + x % step; };
    return {row(0), row(1), row(2), row(3), cell.width() - x % step};
}
long RasterTile::use_count() const noexcept {
    if (!packed_)
        return bytes_.use_count();
    // Once published, one shared_ptr belongs to the compressed backing.
    const auto external = packed_->published.load(std::memory_order_acquire) ? packed_->pixels.use_count() - 1 : 0;
    return packed_.use_count() + external;
}
bool RasterTile::operator==(const RasterTile& other) const noexcept {
    if (packed_ == other.packed_)
        return bytes_ == other.bytes_;
    auto current = [](const RasterTile& t) {
        if (!t.packed_)
            return t.bytes_.get();
        return t.packed_->published.load(std::memory_order_acquire) ? t.packed_->pixels.get() : nullptr;
    };
    const auto ptr = current(*this);
    return ptr && ptr == current(other);
}
std::size_t RasterTile::byte_size() const noexcept {
    if (!packed_)
        return bytes_ ? bytes_->size() : 0;
    return packed_->published.load(std::memory_order_acquire) ? packed_->pixels->size() : packed_->size;
}
std::span<const std::uint8_t> RasterTile::encoded() const noexcept {
    if (packed_ && !packed_->published.load(std::memory_order_acquire))
        return packed_->compressed;
    return {};
}
void RasterTile::detach() {
    if (!encoded().empty()) {
        bytes_ = packed_->decode();
        packed_.reset();
    } else if (use_count() > 1) {
        bytes_ = std::make_shared<Bytes>(*data());
        packed_.reset();
    }
}
}  // namespace retas
