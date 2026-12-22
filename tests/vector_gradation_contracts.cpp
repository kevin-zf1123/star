#include "retas/vector_gradation.hpp"
#include <bit>
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>
namespace {
using namespace retas;
int checks{};
void check(bool b, const char* message) {
    ++checks;
    if (!b)
        throw std::runtime_error(message);
}
template <class F> void rejects(F f, const char* message) {
    bool failed = false;
    try {
        f();
    } catch (const std::exception&) {
        failed = true;
    }
    check(failed, message);
}
std::shared_ptr<VectorGradationMaterial> material(unsigned flags = 1) {
    auto m = std::make_shared<VectorGradationMaterial>();
    m->flags = flags;
    m->end_x = 32;
    m->minor_ratio_bits = 0x3f000000;
    m->stops = {{0xffff00000000ffffull, 0}, {0xffffffff00000000ull, 0x3f800000}};
    return m;
}
}  // namespace
int main() {
    try {
        auto m = material();
        VectorGradationSampler linear(m);
        check(linear.sample(0, 0) == Pixel{65535, 0, 0, 65535} && linear.sample(32, 0) == Pixel{0, 0, 65535, 65535},
              "native linear endpoint clamp retains all source WORDs");
        check(linear.sample(8, 123) == Pixel{49151, 0, 16383, 65535} &&
                  linear.sample(16, -12) == Pixel{32767, 0, 32767, 65535},
              "literal native 16.16 stop weights for quarter and half axis");
        check(linear.sample(-16, 0) == Pixel{65535, 0, 0, 65535} && linear.sample(64, 0) == Pixel{0, 0, 65535, 65535},
              "outside-axis clamps first and last native stop");
        m = material(2);
        VectorGradationSampler radial(m);
        check(radial.sample(16, 0) == Pixel{32767, 0, 32767, 65535} &&
                  radial.sample(0, 8) == Pixel{32767, 0, 32767, 65535},
              "literal elliptic major and minor half-radius queries");
        check(radial.sample(0, 16) == Pixel{0, 0, 65535, 65535}, "elliptic minor radius reaches last stop");
        m = material();
        m->minor_ratio_bits = 0x7fc01234;
        check(VectorGradationSampler(m).sample(8, 0) == linear.sample(8, 0),
              "dormant linear ratio retains NaN without active interpretation");
        m = material(0xa5a50031);
        check(VectorGradationSampler(m).sample(8, 0) == linear.sample(8, 0),
              "unrecognized F0 dither nibble has native zero coefficient");
        // Tablebyte(0,0)=0;59A640 F32(0.5-127*coefficient), followed by
        // trunc((1-t)*65536): independent source WORD literals.
        const std::array<Pixel, 3> values{
            {{32933, 0, 32601, 65535}, {33432, 0, 32102, 65535}, {35263, 0, 30271, 65535}}};
        for (std::size_t i = 0; i < 3; ++i) {
            m = material(unsigned((i == 0 ? 0x10 : i == 1 ? 0x20 : 0x40) | 1));
            m->end_x = 16;
            check(VectorGradationSampler(m).sample(8, 0) == values[i],
                  "native dither table phase and exact F32 coefficients");
        }
        m = material();
        m->stops = {{0xffff00000000ffffull, 0},
                    {0xffff0000ffff0000ull, 0x3f000000},
                    {0xffffffff00000000ull, 0x3f000000},
                    {0xffffffffffffffffull, 0x3f800000}};
        check(VectorGradationSampler(m).sample(16, 0) == Pixel{0, 65535, 0, 65535},
              "ordered duplicate interior positions select first matching upper node");
        m = material();
        m->stops = {{0x123456789abcdef0ull, 0xbf800000}};
        check(VectorGradationSampler(m).sample(99, -12) == Pixel{0xdef0, 0x9abc, 0x5678, 0x1234},
              "one-stop material is constant without normalization");
        m = material();
        m->stops.front().position_bits = 0xbf800000;
        m->stops.back().position_bits = 0x40000000;
        check(VectorGradationSampler(m).sample(0, 0) == Pixel{43689, 0, 21845, 65535},
              "stop positions outside0..1 remain native interpolation coordinates");
        m = material();
        m->end_x = 0;
        check(VectorGradationSampler(m).sample(999, 333) == Pixel{65535, 0, 0, 65535},
              "collapsed linear axis samples parameter0");
        m = material();
        m->end_x = 50000;
        check(VectorGradationSampler(m).sample(25000, 0) == Pixel{32767, 0, 32767, 65535},
              "saturated L2 triggers native full-double ratio fallback");
        {
            auto alias = material();
            VectorGradationSampler frozen(alias);
            alias->start_x = 16;
            alias->end_x = 64;
            alias->flags = 2;
            alias->minor_ratio_bits = 0;
            alias->stops.clear();
            check(
                frozen.sample(8, 0) == Pixel{49151, 0, 16383, 65535} &&
                    frozen.sample(32, 0) == Pixel{0, 0, 65535, 65535},
                "prepared sampler owns a coherent immutable snapshot when caller mutates or clears every source field");
            frozen.admit_rectangle(0, 0, 32, 32);
            check(true, "query admission reads the same frozen axis and material after mutable alias invalidation");
        }
        m = material();
        m->flags = 3;
        rejects([&] { (void)VectorGradationSampler(m); }, "unknown active gradation type rejects");
        m = material();
        m->stops.clear();
        rejects([&] { (void)VectorGradationSampler(m); }, "empty active stop list rejects");
        m = material();
        m->stops[0].position_bits = 0x7fc01234;
        rejects([&] { (void)VectorGradationSampler(m); }, "nonfinite active position rejects");
        m = material();
        std::swap(m->stops[0], m->stops[1]);
        rejects([&] { (void)VectorGradationSampler(m); }, "descending active list cannot be sorted silently");
        m = material(2);
        m->minor_ratio_bits = 0;
        rejects([&] { (void)VectorGradationSampler(m); }, "zero elliptic ratio rejects");
        m = material(2);
        m->end_x = 0;
        rejects([&] { (void)VectorGradationSampler(m); }, "collapsed elliptic axis rejects");
        m = material();
        m->start_x = std::numeric_limits<int>::min();
        rejects([&] { (void)VectorGradationSampler(m); }, "axis signed DWORD subtraction overflow rejects");
        m = material();
        VectorGradationSampler safe(m);
        rejects([&] { safe.admit_rectangle(std::numeric_limits<int>::min(), 0, 1, 1); },
                "query subtraction is certified before rendering allocation");
        m = material();
        m->stops.resize(100001);
        rejects([&] { (void)VectorGradationSampler(m); }, "prepared sampler bounds metadata before traversal");
        std::cout << checks << " native vector gradation sampler checks passed\n";
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
