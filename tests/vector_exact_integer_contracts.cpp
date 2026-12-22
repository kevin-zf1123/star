#include "../src/io/cel/vector_exact_integer.hpp"
#include <array>
#include <iostream>
#include <limits>
#include <stdexcept>

using retas::vector_archive_detail::PortableExactInteger;
int main() {
    try {
        constexpr auto lo = std::numeric_limits<std::int64_t>::min(), hi = std::numeric_limits<std::int64_t>::max();
        struct Product {
            std::int64_t a, b;
            std::uint64_t low, high;
        };
        // Literal words computed independently with arbitrary-precision integers.
        constexpr std::array<Product, 12> products{{
            {lo, lo, 0x0000000000000000ULL, 0x4000000000000000ULL},
            {lo, hi, 0x8000000000000000ULL, 0xc000000000000000ULL},
            {hi, hi, 0x0000000000000001ULL, 0x3fffffffffffffffULL},
            {lo, -1LL, 0x8000000000000000ULL, 0x0000000000000000ULL},
            {lo, 1LL, 0x8000000000000000ULL, 0xffffffffffffffffULL},
            {hi, -1LL, 0x8000000000000001ULL, 0xffffffffffffffffULL},
            {-1LL, -1LL, 0x0000000000000001ULL, 0x0000000000000000ULL},
            {0LL, lo, 0x0000000000000000ULL, 0x0000000000000000ULL},
            {1152921504606846975LL, 1152921504606846973LL, 0xc000000000000003ULL, 0x00ffffffffffffffULL},
            {-1152921504606846975LL, 1152921504606846973LL, 0x3ffffffffffffffdULL, 0xff00000000000000ULL},
            {4294967297LL, 4294967295LL, 0xffffffffffffffffULL, 0x0000000000000000ULL},
            {576460752303423488LL, -576460752303423488LL, 0x0000000000000000ULL, 0xffc0000000000000ULL},
        }};
        int checks = 0;
        const auto check = [&](bool value) {
            ++checks;
            if (!value)
                throw std::runtime_error("exact signed128 predicate arithmetic mismatch");
        };
        for (const auto& p : products) {
            const auto result = PortableExactInteger::product(p.a, p.b);
            check(result.low == p.low && result.high == p.high);
            check(PortableExactInteger::product(p.b, p.a) == result);
            check((result < 0) == ((p.a < 0) != (p.b < 0) && p.a && p.b));
            check(result + -result == 0 && result - result == 0);
        }
        const PortableExactInteger carry{UINT64_MAX, 0}, one{1};
        check(carry + one == PortableExactInteger{0, 1});
        check(PortableExactInteger{0, 1} - one == carry);
        check(-PortableExactInteger{0, 1} == PortableExactInteger{0, UINT64_MAX});
        check(-carry == PortableExactInteger{1, UINT64_MAX});
        check(PortableExactInteger{lo} < PortableExactInteger{-1} && PortableExactInteger{-1} < 0 &&
              PortableExactInteger{hi} > 0);
        const auto wide = PortableExactInteger::product(std::int64_t{1} << 60, std::int64_t{1} << 60);
        const auto twice = wide + wide;
        check(twice > wide && twice - wide == wide && -twice < -wide && wide >= wide && wide <= wide);
        std::cout << checks << " exact signed128 arithmetic checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
