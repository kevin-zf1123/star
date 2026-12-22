#include "process.hpp"
#include "lab_lightness.hpp"
#include "photospider/data/storage.hpp"
#include "02-format-color/rgb_basis_math.hpp"
#include "04-mask-morphology/lattice.hpp"
#include "04-mask-morphology/spatial.hpp"
#include "04-mask-morphology/common.hpp"
#include "08-transform/map_kernels.hpp"
#include "08-transform/sampling_kernels.hpp"
#include "09-composite/blend_math.hpp"
#include "common/registry.hpp"
#include <cmath>
#include <bit>
#include <limits>
#include <stdexcept>

namespace retas::canvas {
namespace {
namespace transform = ps::plugin_internal::transform;
namespace gen = ps::plugin_internal::generation;
namespace masks = ps::plugin_internal::mask;
namespace bl = ps::plugin_internal::blend;

std::size_t pixels(int w, int h) {
    if (w < 1 || h < 1 || std::size_t(w) > PTRDIFF_MAX / sizeof(float) / 4 / std::size_t(h))
        throw std::invalid_argument("Invalid working image size");
    return std::size_t(w) * h;
}
void require_size(std::size_t elements, std::size_t expected) {
    if (elements != expected)
        throw std::invalid_argument("Wrong working plane length");
}
struct Poll {
    std::stop_token stop;
    void operator()(std::uint64_t = 0) const {
        if (stop.stop_requested())
            throw std::runtime_error("cancelled");
    }
};
template <class T> transform::Plane<T> plane(T* addr, int w) {
    using Byte = typename transform::Plane<T>::Byte;
    return {reinterpret_cast<Byte*>(addr), std::ptrdiff_t(w * sizeof(T))};
}
[[noreturn]] void report(const ps::Status& s) {
    if (s.code == ps::ErrorCode::ResourceExhausted)
        throw std::bad_alloc();
    throw std::runtime_error(s.message.empty() ? "Image processing failed" : s.message);
}
template <class T> T take(ps::Result<T> r) {
    if (!r.ok())
        report(r.status());
    return r.take_value();
}
struct MaskOps {
    ps::OperationRegistry registry;
    MaskOps() {
        auto status = ps::plugin_internal::register_mask_flood(&registry);
        if (!status.ok())
            report(status);
        status = ps::plugin_internal::register_mask_gaps(&registry);
        if (!status.ok())
            report(status);
        status = ps::plugin_internal::register_mask_morphology(&registry);
        if (!status.ok())
            report(status);
        status = registry.freeze();
        if (!status.ok())
            report(status);
    }
};
}  // namespace
std::size_t page_alignment() noexcept {
    return ps::host_page_alignment();
}
std::shared_ptr<std::uint8_t> allocate_plane_bytes(std::size_t bytes) {
    static const ps::BufferAllocator allocator;
    auto owner = std::make_shared<ps::MutableBuffer>(take(allocator.allocate(bytes)));
    auto* data = owner->data();
    return {std::move(owner), data};
}
void blend(Blend mode, std::span<const float> back, std::span<const float> front, std::span<float> out) {
    require_size(back.size(), out.size());
    require_size(front.size(), out.size());
    if (out.empty())
        return;
    auto apply = [&]<bl::Kind K>() { bl::span<K>(back.data(), front.data(), out.data(), out.size()); };
    switch (mode) {
    case Blend::Normal:
        return apply.template operator()<bl::Kind::Normal>();
    case Blend::Multiply:
        return apply.template operator()<bl::Kind::Multiply>();
    case Blend::Screen:
        return apply.template operator()<bl::Kind::Screen>();
    case Blend::Overlay:
        return apply.template operator()<bl::Kind::Overlay>();
    case Blend::HardLight:
        return apply.template operator()<bl::Kind::HardLight>();
    case Blend::SoftLight:
        return apply.template operator()<bl::Kind::SoftLight>();
    case Blend::Darken:
        return apply.template operator()<bl::Kind::Darken>();
    case Blend::Lighten:
        return apply.template operator()<bl::Kind::Lighten>();
    case Blend::Add:
        return apply.template operator()<bl::Kind::LinearDodge>();
    case Blend::Subtract:
        return apply.template operator()<bl::Kind::Subtract>();
    case Blend::Difference:
        return apply.template operator()<bl::Kind::Difference>();
    case Blend::Exclusion:
        return apply.template operator()<bl::Kind::Exclusion>();
    case Blend::Burn:
        return apply.template operator()<bl::Kind::ColorBurn>();
    case Blend::Dodge:
        return apply.template operator()<bl::Kind::ColorDodge>();
    case Blend::LinearBurn:
        return apply.template operator()<bl::Kind::LinearBurn>();
    case Blend::LinearLight:
        return apply.template operator()<bl::Kind::LinearLight>();
    case Blend::VividLight:
        return apply.template operator()<bl::Kind::VividLight>();
    case Blend::PinLight:
        return apply.template operator()<bl::Kind::PinLight>();
    case Blend::HardMix:
        return apply.template operator()<bl::Kind::HardMixVivid>();
    }
    throw std::invalid_argument("Unknown working blend");
}

void matte(MatteChannel channel, std::span<const float> r, std::span<const float> g, std::span<const float> b,
           std::span<const float> a, std::span<float> result) {
    require_size(r.size(), a.size());
    require_size(g.size(), a.size());
    require_size(b.size(), a.size());
    require_size(result.size(), a.size());
    if (result.empty())
        return;
    if (channel == MatteChannel::Alpha)
        return blend(Blend::Normal, a, a, result);
    if (channel != MatteChannel::Luma) {
        const auto component = channel == MatteChannel::Red ? r : channel == MatteChannel::Green ? g : b;
        return blend(Blend::Multiply, component, a, result);
    }
    namespace basis = ps::plugin_internal::basis_ops;
    using Profile = basis::SequenceProfile;
    static const auto y = [] {
        basis::Matrix m{};
        for (unsigned i = 0; i < 3; ++i)
            m[i] = basis::number(lab_d50::y_weights[i]);
        return basis::ExactRow(m, 0);
    }();
    static const auto cpu = [] {
        for (auto p : {Profile::AppleSilicon, Profile::X86Avx2})
            if (ps::plugin_internal::numeric_ops::sequence_profile_available(p).ok())
                return p;
        return Profile::Strict;
    }();
    // Decode straight sRGB, evaluate the D50 Y row with PhotoSpider,
    // then apply the Lab transfer before multiplying by coverage.
    basis::CandidateBlock block;
    std::array<float, basis::block_size> gray{};
    for (std::size_t first = 0; first < a.size(); first += basis::block_size) {
        const auto count = unsigned(std::min(a.size() - first, gray.size()));
        for (unsigned i = 0; i < count; ++i) {
            block.input[0][i] = lab_d50::linear_sample(r[first + i]);
            block.input[1][i] = lab_d50::linear_sample(g[first + i]);
            block.input[2][i] = lab_d50::linear_sample(b[first + i]);
        }
        basis::candidates(&block, count, y, cpu);
        for (unsigned i = 0; i < count; ++i)
            gray[i] = float(lab_d50::lightness(block.value[i]));
        blend(Blend::Multiply, {gray.data(), count}, a.subspan(first, count), result.subspan(first, count));
    }
}
void affine_map(const std::array<double, 6>& inverse, int left, int top, int w, int h, std::span<float> xy,
                std::stop_token stop) {
    const auto n = pixels(w, h);
    require_size(xy.size(), 2 * n);
    if (!std::ranges::all_of(inverse, [](double v) { return std::isfinite(v); }))
        throw std::invalid_argument("Invalid transform");
    try {
        transform::affine_coordinates<float>(inverse, left, top, 0, 0, h, w, plane(xy.data(), w),
                                             plane(xy.data() + n, w), {}, false, Poll{stop});
    } catch (const ps::Status& e) {
        report(e);
    }
}

template <int C>
static void sample_planes(std::span<const float> source, int src_w, int src_h, std::span<const float> xy,
                          std::span<float> dest, int w, int h, std::stop_token stop) {
    const auto n = pixels(w, h), m = pixels(src_w, src_h);
    require_size(source.size(), C * m);
    require_size(xy.size(), 2 * n);
    require_size(dest.size(), C * n);
    std::array<transform::Plane<const float>, C> input;
    std::array<transform::Plane<float>, C> output;
    for (int c = 0; c < C; ++c) {
        input[c] = plane(source.data() + c * m, src_w);
        output[c] = plane(dest.data() + c * n, w);
    }
    const std::uint8_t one = 1;
    const transform::Plane<const std::uint8_t> valid{&one, 0, 0};
    const float fill[C]{};
    if (!std::ranges::all_of(xy, [](float f) { return std::isfinite(f); }))
        throw std::invalid_argument("Invalid sampling coordinates");
    try {
        transform::sample_linear_clamp<float, C>(input.data(), output.data(), fill, C, plane(xy.data(), w),
                                                 plane(xy.data() + n, w), valid, src_w, src_h, 0, 0, h, w, Poll{stop});
    } catch (const ps::Status& e) {
        report(e);
    }
}
const CubicWeights& cubic_weights() {
    static const auto table = [] {
        CubicWeights result;
        const transform::FilterOptions filter{transform::Filter::Keys};
        for (unsigned i = 0; i <= cubic_phases; ++i) {
            const double t = double(i) / cubic_phases;
            for (unsigned k = 0; k < 4; ++k)
                result[i][k] = float(transform::kernel_value(filter, std::abs(k - 1. - t)));
        }
        return result;
    }();
    return table;
}
void sample_rgba(std::span<const float> source, int src_w, int src_h, std::span<const float> xy, std::span<float> dest,
                 int w, int h, std::stop_token stop) {
    sample_planes<4>(source, src_w, src_h, xy, dest, w, h, stop);
}
void sample_alpha(std::span<const float> source, int src_w, int src_h, std::span<const float> xy, std::span<float> dest,
                  int w, int h, std::stop_token stop) {
    sample_planes<1>(source, src_w, src_h, xy, dest, w, h, stop);
}
namespace {
void mask_pass(const char* operation, const gen::Parameters& parameters, std::span<const float> first,
               std::span<const float> second, std::span<float> out, int w, int h, std::stop_token stop) {
    const auto n = pixels(w, h);
    require_size(first.size(), n);
    if (!second.empty())
        require_size(second.size(), n);
    require_size(out.size(), n);
    const unsigned count = second.empty() ? 1 : 2;
    Poll{stop}();
    static const MaskOps ops;
    // One tightly packed HW tensor per port. The operator's whole-plane
    // frontier is shared by all seeds, including seeds on either side of a tile.
    const auto shape = std::vector<std::uint64_t>{std::uint64_t(h), std::uint64_t(w)};
    try {
        const auto schema =
            std::make_shared<const ps::SchemaTemplate>(masks::spatial_schema(ps::ElementType::Float32, shape));
        std::vector<ps::OperationMetadata> inputs_meta(count, ps::OperationMetadata{schema});
        const auto ready = take(ops.registry.prepare_operation(operation, inputs_meta, parameters));
        const auto* program = static_cast<const gen::Program*>(ready->state());
        const auto grid = take(ps::TileGrid::from_schema(*schema, std::bit_ceil(std::uint64_t(std::max(w, h)))));
        const auto bytes = n * sizeof(float);
        gen::Kernel kernel{program, {}, {}, {{0, 0}}};
        ps_kernel_layout_v8 layout{2, PS_ELEMENT_FLOAT32_V8, {shape[0], shape[1]}, {}, {std::int64_t(w) * 4, 4}};
        ps_kernel_const_view_v8 inputs[2]{};
        for (unsigned i = 0; i < count; ++i) {
            kernel.input_base.push_back(i);
            kernel.groups.push_back({i, 0, grid, ps::ElementType::Float32, {{0, i}}});
            inputs[i] = {i ? second.data() : first.data(), bytes, 0, &layout, PS_KERNEL_DOMAIN_HOST_V8, i, 0, 0, 0};
        }
        const ps_kernel_mutable_view_v8 output{out.data(), bytes, 0, &layout, PS_KERNEL_DOMAIN_HOST_V8, 0, 0, 0, 0};
        const auto need = program->task_scratch(0, masks::invocation_region(layout));
        auto scratch = need ? allocate_plane_bytes(need) : std::shared_ptr<std::uint8_t>{};
        const ps_kernel_scratch_v8 temp{scratch.get(), need, PS_KERNEL_DOMAIN_HOST_V8, 0};
        const std::uint64_t refs[2]{1, 2};
        const ps_kernel_invocation_v8 args{
            sizeof(ps_kernel_invocation_v8),
            PS_FIXED_INVOCATION_ABI_VERSION_8,
            &kernel,
            inputs,
            count,
            1,
            &output,
            &temp,
            need ? 1u : 0u,
            0,
            nullptr,
            0,
            {&stop,
             [](const void* s) -> std::uint32_t { return static_cast<const std::stop_token*>(s)->stop_requested(); }},
            refs};
        program->run(kernel, args);
    } catch (const ps::Status& e) {
        report(e);
    }
}
}  // namespace
namespace {
// For a large drawing the general multi-source kernel reserves two 64-bit
// positions per pixel. Most ink masks instead have long horizontal runs.
// Mark an entire run once and queue only its extent. A seed on a barrier
// is itself reachable, as in the strict barrier kernel.
template <class T>
void flood_runs(std::span<const T> seeds, std::span<const T> walls, std::span<T> result, int w, int h, bool diagonal,
                std::stop_token stop) {
    constexpr std::uint8_t wall = 1, seed = 2, seen = 3;
    std::shared_ptr<std::uint8_t> memory;
    std::uint8_t* state;
    if constexpr (std::is_same_v<T, std::uint8_t>)
        state = result.data();
    else {
        memory = allocate_plane_bytes(seeds.size());
        state = memory.get();
    }
    const auto check = Poll{stop};
    struct Run {
        int y, left, right;
    };
    std::vector<Run> pending;
    auto row = [&](int y) { return state + std::size_t(y) * w; };
    for (int y = 0; y < h; ++y) {
        check();
        auto* p = row(y);
        auto at = std::size_t(y) * w;
        for (int x = 0; x < w; ++x)
            p[x] = seeds[at + x] != 0 ? seed : std::uint8_t(walls[at + x] != 0);
    }
    auto discover = [&](int y, int x) {
        auto* p = row(y);
        int left = x, right = x + 1;
        while (left > 0 && !(p[left - 1] & wall))
            --left;
        while (right < w && !(p[right] & wall))
            ++right;
        std::fill(p + left, p + right, seen);
        pending.push_back({y, left, right});
        return right;
    };
    for (int y = 0; y < h; ++y) {
        check();
        auto* p = row(y);
        for (int x = 0; x < w;) {
            if (p[x] != seed) {
                ++x;
                continue;
            }
            x = discover(y, x);
            while (!pending.empty()) {
                check();
                auto span = pending.back();
                pending.pop_back();
                if (diagonal) {
                    if (span.left > 0)
                        --span.left;
                    if (span.right < w)
                        ++span.right;
                }
                for (int other : {span.y - 1, span.y + 1}) {
                    if (unsigned(other) >= unsigned(h))
                        continue;
                    auto* q = row(other);
                    for (int a = span.left; a < span.right;)
                        if (q[a] & wall)
                            ++a;
                        else
                            a = discover(other, a);
                }
            }
        }
    }
    for (int y = 0; y < h; ++y) {
        check();
        auto* p = row(y);
        auto* dst = result.data() + std::size_t(y) * w;
        for (int x = 0; x < w; ++x)
            dst[x] = T(p[x] == seen);
    }
}
}  // namespace
void flood_binary(std::span<const std::uint8_t> seeds, std::span<const std::uint8_t> barriers,
                  std::span<std::uint8_t> out, int w, int h, bool diagonal, std::stop_token stop) {
    const auto n = pixels(w, h);
    require_size(seeds.size(), n);
    require_size(barriers.size(), n);
    require_size(out.size(), n);
    if (out.data() == seeds.data() || out.data() == barriers.data())
        throw std::invalid_argument("fill.invalid");
    Poll{stop}();
    flood_runs(seeds, barriers, out, w, h, diagonal, stop);
}
void flood(std::span<const float> seeds, std::span<const float> barriers, std::span<float> out, int w, int h,
           bool diagonal, std::stop_token stop) {
    const auto n = pixels(w, h);
    require_size(seeds.size(), n);
    require_size(barriers.size(), n);
    require_size(out.size(), n);
    Poll{stop}();
    if (n >= 256 * 256)
        return flood_runs(seeds, barriers, out, w, h, diagonal, stop);
    mask_pass("mask.flood_barrier_strict", {{"connectivity", std::int64_t(diagonal ? 8 : 4)}}, seeds, barriers, out, w,
              h, stop);
}
void boundary_weights(std::span<const std::uint8_t> labels, std::span<double> weights, int width, int height,
                      std::stop_token stop) {
    const auto n = pixels(width, height);
    require_size(labels.size(), n);
    require_size(weights.size(), n);
    Poll{stop}();
    const auto w = std::size_t(width), h = std::size_t(height);
    ps_kernel_invocation_v8 request{};
    request.cancellation = {
        &stop, [](const void* p) -> std::uint32_t { return static_cast<const std::stop_token*>(p)->stop_requested(); }};
    const gen::Work work{request, UINT64_MAX};
    masks::Visits visits{work};
    // Reuse the nearest-site workspace for both colours. Exterior pixels
    // outside this crop are never candidate features.
    auto nearest = std::make_unique_for_overwrite<masks::Site[]>(n);
    std::vector<masks::FeatureParabola> hull(h + 2);
    std::vector<std::uint8_t> binary((w + 2) * (h + 2));
    try {
        for (unsigned set : {1u, 2u}) {
            for (std::size_t y = 0; y < h; ++y) {
                Poll{stop}();
                auto* row = binary.data() + (y + 1) * (w + 2) + 1;
                for (std::size_t x = 0; x < w; ++x)
                    row[x] = labels[y * w + x] == set;
            }
            masks::lattice_l2_sites(binary.data(), h, w, false, false, nearest.get(), hull.data(), &visits);
            visits.flush();
            if (nearest[0].x == INT64_MIN)
                throw std::invalid_argument("Missing contour boundary");
            for (std::size_t y = 0; y < h; ++y) {
                Poll{stop}();
                for (std::size_t x = 0; x < w; ++x) {
                    auto i = y * w + x;
                    auto dx = std::int64_t(x) - nearest[i].x, dy = std::int64_t(y) - nearest[i].y;
                    const auto distance = std::sqrt(double(dx * dx + dy * dy));
                    if (set == 1)
                        weights[i] = distance;
                    else
                        weights[i] /= weights[i] + distance;
                }
            }
        }
    } catch (const ps::Status& e) {
        report(e);
    }
}
void bridge_gaps(std::span<const float> source, std::span<float> out, int w, int h, unsigned max_gap,
                 std::stop_token stop) {
    mask_pass("mask.bridge_axis_gaps_strict", {{"maximum_gap", std::int64_t(max_gap)}}, source, {}, out, w, h, stop);
}
void scale_mask(std::span<const float> source, std::span<float> out, int w, int h, int radius, bool round,
                std::stop_token stop) {
    if (radius < -256 || radius > 256)
        throw std::invalid_argument("fill.invalid");
    mask_pass(radius < 0 ? "mask.erode_strict" : "mask.dilate_strict",
              {{"footprint", std::string(round ? "disk" : "square")}, {"radius", std::int64_t(std::abs(radius))}},
              source, {}, out, w, h, stop);
}
}  // namespace retas::canvas
