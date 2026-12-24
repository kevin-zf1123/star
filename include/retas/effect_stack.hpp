#pragma once
#include "raster.hpp"
#include <optional>
#include <array>
#include <memory>
#include <stop_token>
#include <string_view>

namespace retas {
struct MaskSource {
    enum class Kind : std::uint8_t { Layer, Group, Drawing };
    enum class Channel : std::uint8_t { Alpha, Luma, Red, Green, Blue };
    Kind kind{};
    Channel channel{};
    std::uint64_t id{};  // persistent per-document layer ID or folder ID
    std::string track, drawing;
    std::int8_t bank{-1};
    bool operator==(const MaskSource&) const = default;
};
}  // namespace retas
namespace retas::fx {
struct Target {
    std::uint64_t group{};
    unsigned ordinal{};  // one-based position in the owner's stack
    explicit operator bool() const { return ordinal != 0; }
    auto operator<=>(const Target&) const = default;
};
// Stable operation numbers are shared by the packed RGBA8 kernels.
// Project files use names so the menu order is not a wire contract.
enum class Op : std::uint32_t {
    Brightness = 1,
    HSL = 2,
    Exposure = 3,
    Levels = 4,
    AutoLevels = 5,
    Curve = 6,
    Balance = 7,
    Posterize = 8,
    Invert = 9,
    Threshold = 10,
    Gradient = 11,
    Match = 12,
    Grayscale = 13,
    Sepia = 14,
    Blur = 15,
    SoftBlur = 16,
    Gaussian = 17,
    Box = 18,
    Lens = 19,
    Motion = 20,
    Radial = 21,
    Spin = 22,
    Smooth = 23,
    Sharpen = 24,
    SharpMore = 25,
    Unsharp = 26,
    HighPass = 27,
    Dust = 28,
    LineWidth = 29,
    Median = 30,
    Jpeg = 31,
    Edge = 32,
    Emboss = 33,
    Mosaic = 34,
    Crystal = 35,
    Noise = 36,
    Perlin = 37,
    Aberration = 38,
    Normal = 39,
    Pencil = 40,
    Artistic = 41,
    Film = 42,
    Pinch = 43,
    Ripple = 44,
    Surface = 45,
    Panorama = 46,
    Geometric = 47,
    Polar = 48,
    Zigzag = 49,
    Wave = 50,
    Twirl = 51,
    Fisheye = 52,
    Border = 53,
    Tone = 54,
    Extract = 55,
    Texture = 56,
    Watercolor = 57,
    LayerColor = 58,
};
enum class Group { Tone, Blur, Detail, Art, Distort, Layer };
struct Field {
    std::string_view label;
    float low{}, high{}, initial{}, step{1};
};
struct Definition {
    Op op;
    Group group;
    std::string_view key;
    unsigned count;
    std::array<Field, 8> fields{};
};
struct Stop {
    float position{};       // horizontal coordinate in [0,1]
    std::uint32_t color{};  // 0xRRGGBB, gray points on a tone curve
    bool operator==(const Stop&) const = default;
};
struct Node {
    Op op{};
    std::array<float, 8> p{};
    bool enabled{true};
    float opacity{1};
    std::vector<Stop> stops;
    std::shared_ptr<const Raster> mask;
    std::optional<MaskSource> mask_source;
    bool mask_enabled{true}, mask_inverted{};
    bool operator==(const Node&) const = default;
};
struct Stack {
    std::vector<Node> nodes;  // ordered from first to last
    bool adjustment{};        // filter the accumulated backing instead of the layer's own ink
    bool operator==(const Stack&) const = default;
    bool active() const noexcept;
    bool texture() const noexcept;
};
inline constexpr unsigned max_nodes = 128;
std::span<const Definition> catalog() noexcept;
const Definition& describe(Op);
Node make(Op);
void validate(const Stack&);
void change(Node&, unsigned field, float value);
// The source is a binding in the host storage tree, never a pointer.
Bytes encode_graph(const Stack&, std::uint64_t binding = 1);
Stack decode_graph(std::span<const std::uint8_t>, std::uint64_t expected_binding = 1);

using Word = std::uint32_t;
struct Grid {
    int width{}, height{};
    double scale{1};  // samples per document pixel
    double dpi{144};
    bool operator==(const Grid&) const = default;
    std::size_t count() const;
};
enum class PassKind : unsigned {
    Table = 1,
    LumaTable,
    Matrix,
    Hue,
    BlurX,
    BlurY,
    Detail,
    MinimumX,
    MinimumY,
    MaximumX,
    MaximumY,
    Pixel,
    Mix
};
struct Pass {
    Op op{};
    PassKind kind{};
    std::array<float, 8> p{};
    float opacity{1};
    // Indices in the host's immutable source / scratch set. Index zero is input.
    unsigned input{}, base{}, output{}, node_index{};
    std::array<Word, 256> table{};
};
struct Plan {
    Grid grid;
    std::vector<Pass> steps;
    unsigned slots{1};
    std::vector<unsigned> outputs;  // published slot after each graph node
};
Plan prepare(Grid, const Stack&, std::span<const Word> source = {});
void run_pass(const Pass&, Grid, std::span<const Word>, std::span<const Word>, std::span<Word>, std::stop_token = {});

// One host per document preview or worker. No global cache contains user
// artwork. A new source revision invalidates the prefix retained by the host.
class Host {
    struct State;
    std::unique_ptr<State> state_;

public:
    Host();
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    void clear();
    std::size_t bytes() const;
    std::size_t reused() const;
    void run(Grid, const Stack&, std::span<const Word> source, std::span<Word> destination, std::uint64_t revision = 0,
             std::stop_token = {});
};
}  // namespace retas::fx
