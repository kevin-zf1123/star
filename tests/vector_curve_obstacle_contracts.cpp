#include "../src/vector/geometry/vector_curve_query.hpp"
#include <bit>
#include <iostream>

using namespace retas;
using namespace retas::vector_probe_detail;
using namespace retas::vector_query_detail;
namespace {
int checks{};
void check(bool b, const char* why) {
    ++checks;
    if (!b)
        throw std::runtime_error(why);
}
struct Literal {
    int x, y;
    std::uint32_t target, probe;
};
void literal(const std::vector<Hit>& actual, std::initializer_list<Literal> expected, const char* why) {
    check(actual.size() == expected.size(), why);
    std::size_t i{};
    for (auto h : expected) {
        const auto& a = actual[i++];
        check(a.point == VectorFaceVertex{h.x, h.y}, why);
        check(std::bit_cast<std::uint32_t>(a.target_parameter) == h.target, why);
        check(std::bit_cast<std::uint32_t>(a.probe_parameter) == h.probe, why);
    }
}
template <class F> void rejects(F f, const char* why) {
    bool rejected{};
    try {
        f();
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected, why);
}
}  // namespace
int main() {
    try {
        std::uint64_t work{};
        Budget b{work, {}};
        const Curve straight{{0, 0}, {4, 0}, {8, 0}, false}, vertical{{2, -4}, {INT32_MIN, INT32_MAX}, {2, 4}, true};
        literal(cross_obstacle(straight, vertical, b), {{2, 0, 0x3e800000, 0x3f000000}},
                "mode0 Bezier chord crossing stores ordered F32 roles");
        auto inactive = straight;
        inactive.linear = true;
        literal(cross_obstacle(inactive, vertical, b), {{2, 0, 0x3e800000, 0x3f000000}},
                "obstacle this remains Bezier despite input MC bit0");
        // 593330 Y extremum .5 gives seam(4,1); mode0 is flat. In mode1
        // C(16,12)→seam(16,6), left C(8,6) is nonflat and splits at(8,4).
        const Curve arch{{0, 0}, {4, 3}, {8, 0}, false}, v{{2, -5}, {INT32_MAX, INT32_MIN}, {2, 5}, true};
        literal(cross_obstacle(arch, v, b), {{2, 0, 0x3e800000, 0x3f0ccccd}},
                "mode0 retains integer split before finite chord query");
        literal(cross_mode1(arch, v, b), {{2, 1, 0x3e800000, 0x3f19999a}, {2, 1, 0x3e800000, 0x3f19999a}},
                "mode1 x4 subdivision changes obstacle point and t probe");
        literal(cross_mode1(v, arch, b), {{2, 1, 0x3f19999a, 0x3e800000}, {2, 1, 0x3f19999a, 0x3e800000}},
                "linear this delegates to Bezier and exchanges t only");
        literal(cross_mode0(v, arch, b), {{2, 0, 0x3f0ccccd, 0x3e800000}},
                "typed mode0 exchanges roles without mode1 scaling");
        inactive = arch;
        inactive.linear = true;
        literal(cross_obstacle(inactive, v, b), {{2, 0, 0x3e800000, 0x3f0ccccd}},
                "forced Bezier consumes saved control even when linear flag set");
        literal(cross_mode1(arch, {{2, -5}, {2, 0}, {2, 5}, false}, b),
                {{2, 1, 0x3e800000, 0x3f19999a}, {2, 1, 0x3e800000, 0x3f19999a}},
                "Bezier probe retains its own piece roles rather than forced-line dispatch");
        auto forced = Curve{{0, 0}, {16, 16}, {0, 8}, true};
        literal(cross_obstacle(forced, {{2, 9}, {}, {4, 9}, true}, b), {{3, 9, 0x3f555556, 0x3f400000}},
                "forced obstacle evaluates control where typed linear target is disjoint");
        literal(cross_mode0(forced, {{2, 9}, {}, {4, 9}, true}, b), {},
                "typed mode0 uses actual RVLinearLine inactive control");
        auto reverse = arch;
        std::swap(reverse.start, reverse.end);
        literal(cross_obstacle(reverse, v, b), {{2, 0, 0x3f400000, 0x3f0ccccd}},
                "reverse target preserves original parameter orientation");
        auto reverse_v = v;
        std::swap(reverse_v.start, reverse_v.end);
        literal(cross_mode1(arch, reverse_v, b), {{2, 1, 0x3e800000, 0x3ecccccd}, {2, 1, 0x3e800000, 0x3ecccccd}},
                "mode1 reverse probe keeps target t and complements probe t");
        // Native X split .5; suffix Y split F32(1/3) gives lo3f2aaaab,
        // hi F32(.5+.5)=1. Suffix chord(7,10)→(0,8) at y9
        // crosses x3.5, local .5; remap yields F32 .83333337=3f555556.
        const Curve xy{{0, 0}, {16, 16}, {0, 8}, false}, horizontal{{2, 9}, {}, {4, 9}, true};
        literal(cross_obstacle(xy, horizontal, b), {{3, 9, 0x3f555556, 0x3f400000}},
                "X then Y split retains saved F32 root and remapped parameter");
        // Reverse LIFO pieces retain duplicate tangent seam records from
        // both half-open boxes, whose +1 bounds include the integer seam.
        const Curve dome{{0, 0}, {8, 8}, {16, 0}, false}, tangent{{-1, 4}, {}, {17, 4}, true};
        literal(cross_obstacle(dome, tangent, b), {{8, 4, 0x3f000000, 0x3f000000}, {8, 4, 0x3f000000, 0x3f000000}},
                "tangent seam duplicate hits are not deduplicated");
        literal(cross_obstacle(straight, {{2, 0}, {}, {6, 0}, true}, b),
                {{2, 0, 0x3e800000, 0}, {6, 0, 0x3f400000, 0x3f800000}},
                "coincident endpoints retain native first-target then peer order");
        literal(cross_obstacle(straight, {{8, -4}, {}, {8, 4}, true}, b), {{8, 0, 0x3f800000, 0x3f000000}},
                "closed endpoint parameter1 remains accepted");
        literal(cross_obstacle(straight, {{0, -4}, {}, {0, 4}, true}, b), {{0, 0, 0, 0x3f000000}},
                "closed endpoint parameter0 remains accepted");
        literal(cross_obstacle(straight, {{4, 0}, {}, {4, 0}, true}, b), {{4, 0, 0x3f000000, 0}},
                "degenerate probe gets native nearest fallback on target");
        literal(cross_obstacle({{4, 0}, {4, 0}, {4, 0}, false}, {{4, -4}, {}, {4, 4}, true}, b),
                {{4, 0, 0, 0x3f000000}}, "degenerate target within squared2 tolerance returns own endpoint");
        literal(cross_obstacle({{0, 0}, {8, -3}, {16, 0}, false}, {{4, 0}, {}, {4, 0}, true}, b),
                {{3, -1, 0x3e70f0f1, 0}},
                "near-probe fallback emits nearest point on target rather than probe endpoint");
        literal(cross_obstacle({{0, 0}, {4, -1}, {8, 0}, false}, {{2, 0}, {}, {2, 0}, true}, b), {{0, 0, 0, 0}},
                "native first qualified own endpoint fallback includes squared distance4");
        literal(cross_obstacle(straight, {{4, 2}, {}, {4, 2}, true}, b), {},
                "disjoint half-open hulls bypass nearest tolerance");
        literal(cross_mode1({{0, 0}, {INT32_MIN, INT32_MAX}, {8, 0}, true}, vertical, b),
                {{2, 0, 0x3e800000, 0x3f000000}}, "linear-linear mode1 ignores controls and does not scale");
        // DWORD shl2 wraps a +2^30 translation to0 before admission.
        auto alias = arch;
        for (auto* p : {&alias.start, &alias.control, &alias.end}) {
            p->x += 1073741824;
            p->y += 1073741824;
        }
        literal(cross_mode1(alias, v, b), {{2, 1, 0x3e800000, 0x3f19999a}, {2, 1, 0x3e800000, 0x3f19999a}},
                "mode1 DWORD x4 preserves wrap-to-small aliases");
        auto negative = arch;
        for (auto* p : {&negative.start, &negative.control, &negative.end}) {
            p->x -= 8;
            p->y -= 3;
        }
        literal(cross_mode1(negative, {{-6, -8}, {}, {-6, 2}, true}, b),
                {{-6, -2, 0x3e800000, 0x3f19999a}, {-6, -2, 0x3e800000, 0x3f19999a}},
                "negative scaled output uses SAR2 floor not truncation");
        // 5926C0 keeps the unrounded X root for its gate, stores .1 as F32;
        // both split pieces encounter the same integer seam at(0,1).
        literal(cross_obstacle({{0, 0}, {1, 8}, {-8, 16}, false}, {{-1, 1}, {}, {1, 1}, true}, b),
                {{0, 1, 0x3dcccccd, 0x3f000000}, {0, 1, 0x3dcccccd, 0x3f000000}},
                "X extremum stores nonbinary F32 root and duplicate seam roles");
        literal(cross_mode1({{0, -1}, {4, 0}, {8, -1}, false}, {{2, -5}, {}, {2, 5}, true}, b),
                {{2, -1, 0x3e800000, 0x3ed9999a}}, "negative fractional scaled point SAR2 rounds down");
        literal(cross_mode1({{0, 32}, {16, 33}, {64, 32}, false}, {{32, 0}, {}, {32, 64}, true}, b),
                {{32, 32, 0x3f19999a, 0x3f01999a}}, "mode1 flat right chord preserves parameter before integer floor");
        for (auto a : std::array{straight, arch, xy, dome, Curve{{0, 0}, {INT32_MAX, INT32_MIN}, {8, 0}, true}})
            for (auto probe : std::array{vertical, v, horizontal, tangent, Curve{{4, 0}, {}, {4, 0}, true}, arch}) {
                const auto original = cross(a, probe, b), typed = cross_mode0(a, probe, b);
                check(original.size() == typed.size(), "typed mode0 preserves admitted raw query hit count");
                for (std::size_t i = 0; i < original.size(); ++i) {
                    check(original[i].point == typed[i].point &&
                              std::bit_cast<std::uint32_t>(original[i].target_parameter) ==
                                  std::bit_cast<std::uint32_t>(typed[i].target_parameter) &&
                              std::bit_cast<std::uint32_t>(original[i].probe_parameter) ==
                                  std::bit_cast<std::uint32_t>(typed[i].probe_parameter),
                          "typed mode0 preserves exact admitted point and parameter roles");
                }
            }
        literal(cross_mode1({{40000000, 0}, {40000004, 0}, {40000008, 0}, false},
                            {{40000004, 0}, {}, {40000004, 0}, true}, b),
                {{40000004, 0, 0x3f000000, 0}},
                "mode1 temporary nearest accepts certified x4 coordinates above persisted probe domain");
        literal(cross_obstacle({{160000000, 0}, {160000016, 0}, {160000032, 0}, false},
                               {{160000016, 0}, {}, {160000016, 0}, true}, b),
                {{160000016, 0, 0x3f000000, 0}},
                "mode0 nearest uses the numeric leaf domain rather than persisted raw sampler gate");
        auto legacy = cross(arch, v, b);
        literal(legacy, {{2, 0, 0x3e800000, 0x3f0ccccd}}, "legacy three argument query remains unchanged");
        auto extreme = arch;
        extreme.control.x = 536870909;
        rejects([&] { cross_obstacle(extreme, v, b); }, "mode0 rejects consumed control outside bounded domain");
        extreme = arch;
        extreme.control.x = 134217728;
        rejects([&] { cross_mode1(extreme, v, b); }, "mode1 applies bound after DWORD scale");
        rejects([&] { cross_obstacle({{0, 0}, {INT32_MAX, 0}, {8, 0}, true}, v, b); },
                "forced obstacle control remains consumed for admission");
        std::stop_source stopped;
        stopped.request_stop();
        std::uint64_t cancelled{};
        rejects([&] { cross_obstacle(arch, v, {cancelled, stopped.get_token()}); },
                "mode0 cancellation checked before numeric work");
        check(cancelled == 0, "cancelled query does not debit work");
        std::uint64_t exhausted = UINT64_MAX;
        rejects([&] { cross_mode1(arch, v, {exhausted, {}}); }, "mode1 shares checked aggregate work budget");
        check(exhausted == UINT64_MAX, "failed charge preserves budget");
        std::cout << "PASS " << checks << " vector curve obstacle checks\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "FAIL " << e.what() << '\n';
        return 1;
    }
}
