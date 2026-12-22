#include "retas/numeric.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
int checks{};
void check(bool value, const char* message) {
    ++checks;
    if (!value)
        throw std::runtime_error(message);
}
struct Vector {
    std::uint64_t bits;
    std::int32_t expected;
};
// Original PaintMan rtwUtl.dll, PE32 public arithmetic exports, invoked from
// 32-bit PowerShell 5.1.26100.7019. Int/Short share RVA 0xeed0; MulDiv 0xfae0.
// Inputs preserve captured IEEE754 bits, including derived metric values.
// This is runtime numeric evidence, not a PaintMan GUI/pixel oracle.
constexpr std::array vectors{
    Vector{0x0000000000000000ULL, 0},          Vector{0x8000000000000000ULL, 0},
    Vector{0x3FE0000000000000ULL, 0},          Vector{0xBFE0000000000000ULL, 0},
    Vector{0x3FF8000000000000ULL, 1},          Vector{0xBFF8000000000000ULL, -1},
    Vector{0x4004000000000000ULL, 2},          Vector{0xC004000000000000ULL, -2},
    Vector{0x3FDFFE5C91D14E3CULL, 0},          Vector{0xBFDFFE5C91D14E3CULL, 0},
    Vector{0x3FE000D1B71758E2ULL, 0},          Vector{0xBFE000D1B71758E2ULL, 0},
    Vector{0x3FE00346DC5D6388ULL, 0},          Vector{0xBFE00346DC5D6388ULL, 0},
    Vector{0x3FE004189374BC6AULL, 0},          Vector{0xBFE004189374BC6AULL, 0},
    Vector{0x3FE0075F6FD21FF3ULL, 1},          Vector{0xBFE0075F6FD21FF3ULL, -1},
    Vector{0x3FE0083126E978D5ULL, 1},          Vector{0xBFE0083126E978D5ULL, -1},
    Vector{0x3FEFFB15B573EAB3ULL, 1},          Vector{0xBFEFFB15B573EAB3ULL, -1},
    Vector{0x3FEFFBE76C8B4396ULL, 1},          Vector{0xBFEFFBE76C8B4396ULL, 1},
    Vector{0x3FEFFF2E48E8A71EULL, 1},          Vector{0xBFEFFF2E48E8A71EULL, 1},
    Vector{0x4029000000000000ULL, 12},         Vector{0xC029000000000000ULL, -12},
    Vector{0x4029000D1B71758EULL, 12},         Vector{0xC029000D1B71758EULL, -12},
    Vector{0x40290075F6FD21FFULL, 13},         Vector{0xC0290075F6FD21FFULL, -13},
    Vector{0x41DFFFFFFFC00000ULL, 2147483647}, Vector{0xC1E0000000000000ULL, -2147483648},
    Vector{0x3FDFFFFFFFFFFFFFULL, 0},          Vector{0x3FE000D1B71758E2ULL, 0},
    Vector{0x3FE0075F6FD21FF2ULL, 1},          Vector{0x4004000000000000ULL, 2},
    Vector{0x4016AD5AB56AD5ABULL, 6},
};
}  // namespace
int main() {
    using retas::legacy_rt_double_to_int;
    using retas::legacy_rt_mul_div;
    try {
        for (const auto vector : vectors)
            check(legacy_rt_double_to_int(std::bit_cast<double>(vector.bits)) == vector.expected,
                  "original DLL bit-pattern vector mismatch");
        check(legacy_rt_mul_div(25, 50, 100) == 12, "original DLL MulDiv vector mismatch");
        check(legacy_rt_mul_div(3, 50, 100) == 1, "original DLL MulDiv vector mismatch");
        check(legacy_rt_mul_div(-3, 50, 100) == -1, "original DLL MulDiv vector mismatch");
        check(legacy_rt_mul_div(90, 90, 100) == 81, "original DLL MulDiv vector mismatch");
        check(legacy_rt_mul_div(1, 256, 100) == 3, "original DLL MulDiv vector mismatch");
        check(legacy_rt_mul_div(100, 100, 1600) == 6, "original DLL MulDiv vector mismatch");
        check(legacy_rt_mul_div(1, 1, 0) == 0, "original DLL MulDiv vector mismatch");
        check(!legacy_rt_double_to_int(std::numeric_limits<double>::quiet_NaN()), "reject NaN");
        check(!legacy_rt_double_to_int(std::numeric_limits<double>::infinity()), "reject infinity");
        check(!legacy_rt_double_to_int(-std::numeric_limits<double>::infinity()), "reject negative infinity");
        check(!legacy_rt_double_to_int(2147483648.0), "reject int32 overflow");
        check(!legacy_rt_double_to_int(-2147483649.0), "reject int32 underflow");
        check(!legacy_rt_mul_div(2147483647, 2, 1), "check MulDiv result range");
        check(legacy_rt_double_to_int(2147483647.4) == 2147483647, "guard result rather than input range");
        check(!legacy_rt_double_to_int(2147483647.9), "reject rounded overflow");
        check(legacy_rt_double_to_int(-1.9999) == 0, "retain negative near-integer branch beyond first interval");
        std::cout << checks << " numeric contracts passed\n";
        return 0;
    } catch (const std::exception& exception) {
        std::cerr << "contract " << checks << " failed: " << exception.what() << '\n';
        return 1;
    }
}
