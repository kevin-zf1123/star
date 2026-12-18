#pragma once
#include "retas/studio/render.hpp"
#include <cstring>
namespace retas::studio::ipc {
constexpr std::uint32_t version = 6;
enum MotionMode : std::uint32_t { Editing, Motion, MotionWithShadow };
enum class Status : std::uint32_t { Waiting, Complete, Failed };
struct Header {
    std::uint32_t protocol = version;
    Status status = Status::Waiting;
    std::uint64_t id{}, generation{}, input_size{}, message_size{};
    std::int32_t x{}, y{}, width{}, height{};
    std::uint32_t minimum_width{}, antialias{}, threads{}, has_background{};
    PreviewPixel background{};
    std::uint32_t motion_check{};
};
static_assert(sizeof(Header) == 80 && std::is_trivially_copyable_v<Header>);
static_assert(sizeof(PreviewPixel) == 4 && std::is_trivially_copyable_v<PreviewPixel>);
inline std::size_t area(const Header& h) {
    if (h.width <= 0 || h.height <= 0 || h.x < 0 || h.y < 0 || std::int64_t(h.x) + h.width > INT32_MAX ||
        std::int64_t(h.y) + h.height > INT32_MAX)
        throw std::invalid_argument("Invalid render region");
    return std::size_t(h.width) * h.height;
}
inline std::size_t bytes(const Header& h) {
    if (h.protocol != version || h.motion_check > MotionWithShadow || h.has_background || h.minimum_width > 1 || h.antialias > 1)
        throw std::invalid_argument("Invalid render protocol");
    const auto n = area(h);
    if (h.input_size > capacity::bytes - sizeof(Header) ||
        n > (capacity::bytes - sizeof(Header) - h.input_size) / sizeof(PreviewPixel))
        throw std::length_error("Render memory size overflow");
    return sizeof(Header) + h.input_size + n * sizeof(PreviewPixel);
}
void process(std::span<std::uint8_t>);
std::array<int,2> reduced_size(int width,int height,ThumbnailRequest);
Thumbnail reduce(std::span<const std::uint8_t> mapped_pixels,
                 int width,
                 int height,
                 std::optional<PreviewPixel> background,
                 ThumbnailRequest);
class Child {
    struct Impl;
    std::unique_ptr<Impl> impl_;

public:
    explicit Child(const std::filesystem::path&);
    ~Child();
    void interrupt() noexcept;
    Result render(const RenderKey&, const DocumentData&, unsigned threads);
};
int serve();
} // namespace retas::studio::ipc
