#include "vector_raw_fixture.hpp"
#include "vector_load_expectations.hpp"
#include "vector_combined_clear_marked_fixture.hpp"
#include "vector_combined_clear_full_fixture.hpp"
#include "vector_combined_clear_spatial_fixture.hpp"
#include "vector_combined_clear_middle_fixture.hpp"
#include "../src/vector/edit/vector_combined_clear.hpp"
#include <cstdlib>
#include <iostream>
#include <new>
namespace allocation_hook {
long fail = -1, seen{};
bool active{};
std::stop_source* cancel{};
}  // namespace allocation_hook
void* operator new(std::size_t n) {
    if (allocation_hook::active) {
        const auto at = allocation_hook::seen++;
        if (at == allocation_hook::fail) {
            if (allocation_hook::cancel)
                allocation_hook::cancel->request_stop();
            else
                throw std::bad_alloc();
        }
    }
    if (void* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete[](void* p) noexcept {
    ::operator delete(p);
}
namespace {
using namespace retas;
std::size_t checks{};
void check(bool yes, const char* why) {
    ++checks;
    if (!yes)
        throw std::runtime_error(why);
}
struct Ledger {
    std::uint64_t wire{}, nodes{}, refs{}, storage{}, work{};
};
Ledger ledger(const Layer& l, const VectorPaintArchive& a) {
    Ledger b;
    b.wire = l.specific.size();
    for (const auto& p : l.planes)
        b.wire += p.specific.size();
    b.nodes = a.base.vertices.size() + a.base.scales.size() + a.base.subcurves.size() + a.base.models.size() +
              a.base.crosspoints.size() + a.base.lines.size() + a.loops.size() + a.regions.size() + a.faces.size() +
              a.gradnodes.size() + a.gradations.size() + a.textures.size();
    b.refs = a.border.vertices.size() + a.border.models.size() + a.border.regions.size();
    for (const auto& v : a.base.vertices)
        b.refs += v.value.subcurves.size();
    for (const auto& sc : a.base.subcurves)
        b.refs += sc.value.scales.size();
    for (const auto& m : a.base.models)
        b.refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& lc : a.base.lines)
        b.refs += lc.value.members.size();
    for (const auto& loop : a.loops)
        b.refs += loop.value.members.size();
    for (const auto& r : a.regions)
        b.refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& p : l.planes) {
        Reader reader(p.specific);
        for (int i = 0; i < ((p.family == 0x21110001 || p.family == 0x21120001) ? 1 : 3); ++i) {
            const auto n = reader.i32();
            b.refs += std::uint64_t(n);
            reader.take(std::size_t(n) * 4);
        }
    }
    return b;
}
vector_clear_detail::CombinedClearResult
run(Layer& l, VectorPaintArchive& a, Ledger& b, const std::vector<std::size_t>& selected,
    SelectionLayerState state = SelectionLayerState::Cleared, unsigned flags = 0x300,
    const vector_selection_detail::FrozenNativeSelection* native = nullptr, std::stop_token stop = {}) {
    return vector_clear_detail::clear_combined_pure_faces(a, l, selected, state, native, flags, b.wire, b.nodes, b.refs,
                                                          b.storage, b.work, stop);
}
void complete(DocumentData& actual, const DocumentData& expected) {
    const auto saved = encode_cel(actual), wanted = encode_cel(expected);
    check(saved == wanted, "complete independently authored CEL");
    const auto reopened = decode_cel(saved);
    check(encode_cel(reopened) == retas_test::load_expectation::file(saved), "stable complete save reopen");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), gold = expected.composite(depth),
                   replay = reopened.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x) {
                check(image.pixel(x, y) == gold.pixel(x, y), "all RGBA from independent wanted graph");
                check(replay.pixel(x, y) == gold.pixel(x, y), "all RGBA survive reopening");
            }
    }
}
void marked() {
    namespace f = combined_clear_marked_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (bool warm : {false, true})
                    for (bool cp : {false, true})
                        for (bool mark : {false, true})
                            for (bool paint : {false, true})
                                for (unsigned mask = 0; mask < 16; ++mask)
                                    for (unsigned flags : {0x300u, 0x304u, 0x310u, 0x314u}) {
                                        f::Settings s{mask, reverse, warm, cp, depth, alias};
                                        auto d = decode_cel(f::fixture(s, false, mark, paint));
                                        auto& l = d.layers[0];
                                        if (warm) {
                                            l.runtime_vector_high_water[4] = 8;
                                            l.runtime_vector_high_water[5] = 8;
                                        }
                                        auto a = decode_vector_paint_archive(l);
                                        auto b = ledger(l, a);
                                        auto expected = retas_test::raw_vector_fixture::live_document(
                                            f::fixture(s, true, mark, paint));
                                        if (warm) {
                                            expected.layers[0].runtime_vector_high_water[4] = 8;
                                            expected.layers[0].runtime_vector_high_water[5] = 8;
                                        }
                                        const auto expected_h = f::high_water(s, true);
                                        if (mask) {
                                            expected.layers[0].runtime_vector_high_water[5] = expected_h[5];
                                            if (!cp && !f::endpoints(s).empty())
                                                expected.layers[0].runtime_vector_high_water[4] = expected_h[4];
                                        }
                                        const auto result =
                                            run(l, a, b,
                                                paint ? std::vector<std::size_t>{0, 1} : std::vector<std::size_t>{0});
                                        const bool face = mark && paint;
                                        check(result.performed == (face || mask != 0) &&
                                                  result.erased_faces == unsigned(face) &&
                                                  result.erased_lines == unsigned(mask != 0),
                                              "Face first then selected-MC trim even low10 clear");
                                        const auto bounds = face   ? VectorBounds{32, 32, 225, 225}
                                                            : mask ? VectorBounds{55, 87, 202, 106}
                                                                   : VectorBounds{};
                                        check(result.changed == bounds && result.context == bounds,
                                              "saved Face and LC dirty channels");
                                        l.specific = encode_vector_paint_archive(a);
                                        try {
                                            complete(d, expected);
                                        } catch (...) {
                                            std::cerr << "marked depth=" << depth << " reverse=" << reverse
                                                      << " mask=" << mask << " face=" << mark << " paint=" << paint
                                                      << " flags=" << flags << '\n';
                                            throw;
                                        }
                                    }
}
void full() {
    namespace f = combined_clear_full_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x300u, 0x301u, 0x304u, 0x305u, 0x310u, 0x311u, 0x314u, 0x315u}) {
                auto d = decode_cel(f::source(depth, alias));
                auto& l = d.layers[0];
                auto a = decode_vector_paint_archive(l);
                auto b = ledger(l, a);
                const auto expected = retas_test::raw_vector_fixture::live_document(f::want(depth, alias));
                const auto result = run(l, a, b, {0, 1}, SelectionLayerState::FullPlane, flags);
                check(result.performed && result.erased_faces == 1 && result.erased_lines == 1,
                      "Full both premasks precede Face/Pure phase");
                check(result.changed == VectorBounds{32, 32, 225, 225} && result.context == result.changed,
                      "Full Face/Line damage aggregation");
                l.specific = encode_vector_paint_archive(a);
                complete(d, expected);
                for (int out_depth : {32, 64}) {
                    const auto image = d.composite(out_depth);
                    for (int y = 0; y < 16; ++y)
                        for (int x = 0; x < 16; ++x)
                            check(image.pixel(x, y) == Pixel{}, "full independent transparent RGBA");
                }
            }
}
void spatial_empty() {
    namespace f = combined_clear_spatial_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
                auto d = decode_cel(f::empty(depth, alias));
                auto& l = d.layers[0];
                auto a = decode_vector_paint_archive(l);
                auto b = ledger(l, a);
                RegionSelection selection;
                selection.state = SelectionLayerState::Rectangle;
                selection.bounds = {4, 4, 4, 4};
                auto native = vector_selection_detail::prepare(selection, l.common, 144, b.storage, {b.work, {}});
                const auto result = run(l, a, b, {0, 1}, selection.state, flags, &native);
                check(!result.performed && !result.erased_faces && !result.erased_lines,
                      "spatial converter alone does not set native BOOL");
                check(result.changed == VectorBounds{} && result.context == VectorBounds{64, 64, 129, 129},
                      "spatial converter dirty independent of BOOL");
                l.specific = encode_vector_paint_archive(a);
                complete(d, retas_test::raw_vector_fixture::live_document(f::empty(depth, alias, true)));
            }
}

void middle() {
    namespace f = combined_clear_middle_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
                auto d = decode_cel(f::source(depth, alias));
                auto& l = d.layers[0];
                auto a = decode_vector_paint_archive(l);
                auto b = ledger(l, a);
                RegionSelection selection;
                selection.state = SelectionLayerState::Rectangle;
                selection.bounds = {6, 5, 2, 2};
                auto native = vector_selection_detail::prepare(selection, l.common, 144, b.storage, {b.work, {}});
                const auto result = run(l, a, b, {0}, selection.state, flags, &native);
                check(result.performed && !result.erased_faces && !result.erased_lines,
                      "middle original LC remains, fresh LC excluded from counter");
                check(result.changed == VectorBounds{87, 87, 138, 106} &&
                          result.context == VectorBounds{32, 32, 225, 225},
                      "spatial original MC stroke and converter context");
                l.specific = encode_vector_paint_archive(a);
                complete(d, retas_test::raw_vector_fixture::live_document(f::want(depth, alias)));
            }
}

void existing_corners() {
    namespace f = combined_clear_marked_fixture;
    f::Settings spec{6, false, false, true, 32, 0x21110001};
    auto d = decode_cel(f::fixture(spec, false, true, true));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    auto b = ledger(l, a);
    (void)run(l, a, b, {0, 1});
    l.specific = encode_vector_paint_archive(a);
    const auto expected = retas_test::raw_vector_fixture::live_document(f::fixture(spec, true, true, true));
    try {
        complete(d, expected);
    } catch (...) {
        const auto wanted = decode_vector_paint_archive(expected.layers[0]);
        for (const auto& cp : a.base.crosspoints) {
            std::cerr << "actualCP" << cp.index << ":";
            for (auto word : cp.value.words)
                std::cerr << word << ',';
            std::cerr << '\n';
        }
        for (const auto& cp : wanted.base.crosspoints) {
            std::cerr << "wantCP" << cp.index << ":";
            for (auto word : cp.value.words)
                std::cerr << word << ',';
            std::cerr << '\n';
        }
        throw;
    }
}

void mask_and_cache() {
    namespace f = combined_clear_spatial_fixture;
    for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated})
        for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
            auto d = decode_cel(f::empty(32, 0x21110001));
            auto& l = d.layers[0];
            auto a = decode_vector_paint_archive(l);
            auto b = ledger(l, a);
            auto mask = std::make_shared<BinaryMask>(9, 9);
            for (int y = 1; y < 8; ++y)
                for (int x = 1; x < 8; ++x)
                    mask->set(x, y);
            RegionSelection selection;
            selection.state = SelectionLayerState::Mask;
            selection.bounds = {1, 1, 7, 7};
            selection.mask = mask;
            auto traced = vector_selection_detail::prepare(selection, l.common, 144, b.storage, {b.work, {}});
            check(traced.archive().base.vertices.size() == 3 && traced.archive().base.models.size() == 3,
                  "independent native7x7 closure weld before208 copy");
            auto cached = vector_selection_detail::freeze_cache(traced.archive(), traced.owner(), {0, 0}, b.storage,
                                                                {b.work, {}});
            const auto result =
                run(l, a, b, {0, 1}, state, flags, state == SelectionLayerState::Mask ? &traced : &cached);
            check(!result.performed && !result.erased_faces && !result.erased_lines,
                  "native sampled/cache copy BOOL remains zero");
            check(result.context == VectorBounds{16, 16, 113, 113} && result.changed == VectorBounds{},
                  "independent quadratic primitive control bounds");
            l.specific = encode_vector_paint_archive(a);
            complete(d, retas_test::raw_vector_fixture::live_document(f::empty(32, 0x21110001, true, 2)));
            check(mask->test(1, 1) && mask->test(7, 7) && !mask->test(0, 0), "native208 selection remains immutable");
        }
    auto d = decode_cel(f::empty(32, 0x21110001));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    auto b = ledger(l, a);
    RegionSelection selection;
    selection.state = SelectionLayerState::Mask;
    selection.bounds = {0, 0, 9, 9};
    selection.mask = std::make_shared<BinaryMask>(9, 9);
    auto native = vector_selection_detail::prepare(selection, l.common, 144, b.storage, {b.work, {}});
    check(!native.available(), "empty mask produces NULL208 getter");
    const auto before = encode_cel(d);
    const auto result = run(l, a, b, {0, 1}, selection.state, 0x301, &native);
    l.specific = encode_vector_paint_archive(a);
    check(!result.performed && result.context == VectorBounds{} && encode_cel(d) == before,
          "NULL getter skips all converter and materializer edits");
}

void admission_and_limits() {
    namespace f = combined_clear_marked_fixture;
    f::Settings spec{6, false, false, false, 32, 0x21110001};
    for (int invalid = 0; invalid < 9; ++invalid) {
        auto d = decode_cel(f::fixture(spec, false, true, true));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        auto b = ledger(l, a);
        std::vector<std::size_t> selected{0, 1};
        if (invalid == 0)
            b.wire = 0;
        else if (invalid == 1)
            b.refs = 0;
        else if (invalid == 2)
            b.nodes = 0;
        else if (invalid == 3)
            b.storage = std::uint64_t(PTRDIFF_MAX);
        else if (invalid == 4)
            b.work = UINT64_MAX;
        else if (invalid == 5)
            b.nodes = UINT64_MAX;
        else if (invalid == 6)
            b.refs = UINT64_MAX;
        else if (invalid == 7)
            selected = {0, 0};
        const auto before = encode_vector_paint_archive(a), plane = l.planes[0].specific;
        const auto h = l.runtime_vector_high_water;
        if (invalid == 8)
            a.base.models[4].value.line = -1;
        bool threw = false;
        try {
            (void)run(l, a, b, selected, SelectionLayerState::FullPlane);
        } catch (const std::exception&) {
            threw = true;
        }
        // Full soft retirement needs no fresh CP/LC and is valid at node/ref caps.
        if (invalid == 5 || invalid == 6) {
            check(!threw, "Full soft retirement admits exact resource cap");
            continue;
        }
        check(threw, "joint preflight rejects malformed ownership or exhausted input ledger");
        if (invalid == 8) {
            check(a.base.models[4].value.line == -1, "invalid parent stays unchanged");
            a.base.models[4].value.line = 0;
        }
        check(encode_vector_paint_archive(a) == before && l.planes[0].specific == plane &&
                  l.runtime_vector_high_water == h,
              "preflight precedes Full premark and Face deletion");
    }
    for (bool face : {false, true}) {
        auto d = decode_cel(f::fixture(spec, false, face, true));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        auto b = ledger(l, a);
        b.nodes = UINT64_MAX - 3;
        const auto before = encode_vector_paint_archive(a);
        bool threw = false;
        try {
            (void)run(l, a, b, {0, 1});
        } catch (const std::length_error&) {
            threw = true;
        }
        check(threw != face, "Face-first node refund permits the exact live record peak");
        if (threw)
            check(encode_vector_paint_archive(a) == before, "joint record rejection precedes any Face/Pure edit");
    }
    // A codec-valid nullable material must not require a material record.
    auto d = decode_cel(combined_clear_full_fixture::source(32, 0x21110001));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.faces[1].value.material = -1;
    auto gradient = decode_vector_gradation(a.gradations[0].value);
    gradient.faces.clear();
    a.gradations[0].value = encode_vector_gradation(gradient);
    l.specific = encode_vector_paint_archive(a);
    a = decode_vector_paint_archive(l);
    auto b = ledger(l, a);
    const auto result = run(l, a, b, {0}, SelectionLayerState::FullPlane);
    check(result.erased_lines == 1 && !result.erased_faces, "unselected hidden nullable material admitted");
    // A nullable forward material does not refund its stale raw back-list.
    d = decode_cel(combined_clear_full_fixture::source(32, 0x21110001));
    auto& layer = d.layers[0];
    a = decode_vector_paint_archive(layer);
    a.faces[1].value.material = -1;
    a.faces[1].value.flags |= 0x10000;
    a.base.models[5].value.flags |= 0x10000;
    layer.specific = encode_vector_paint_archive(a);
    a = decode_vector_paint_archive(layer);
    b = ledger(layer, a);
    b.nodes = UINT64_MAX;
    const auto original = encode_vector_paint_archive(a);
    bool bounded = false;
    try {
        (void)run(layer, a, b, {0, 2});
    } catch (const std::length_error&) {
        bounded = true;
    }
    check(bounded && encode_vector_paint_archive(a) == original,
          "nullable raw backlink receives no imaginary joint record refund");
    d = decode_cel(combined_clear_full_fixture::source(32, 0x21110001));
    auto& material_layer = d.layers[0];
    a = decode_vector_paint_archive(material_layer);
    b = ledger(material_layer, a);
    b.refs = UINT64_MAX;
    const auto material_before = encode_vector_paint_archive(a), owner_before = material_layer.planes[0].specific;
    const auto material_h = material_layer.runtime_vector_high_water;
    bounded = false;
    try {
        (void)run(material_layer, a, b, {0, 1, 2}, SelectionLayerState::FullPlane);
    } catch (const std::length_error&) {
        bounded = true;
    }
    check(bounded && encode_vector_paint_archive(a) == material_before &&
              material_layer.planes[0].specific == owner_before &&
              material_layer.runtime_vector_high_water == material_h,
          "nonnull material prefix peak rejected before Full premark and Face edits");
    d = decode_cel(combined_clear_full_fixture::source(32, 0x21110001));
    auto& exact_layer = d.layers[0];
    a = decode_vector_paint_archive(exact_layer);
    b = ledger(exact_layer, a);
    b.refs = UINT64_MAX - 3;
    const auto exact = run(exact_layer, a, b, {0, 1, 2}, SelectionLayerState::FullPlane);
    check(exact.erased_faces == 2 && exact.erased_lines == 1 && b.refs <= UINT64_MAX - 3,
          "nonnull material fits the last three reference slots and refunds its links");
    for (std::uint64_t refs : {UINT64_MAX - 6, UINT64_MAX - 5}) {
        d = decode_cel(combined_clear_full_fixture::source(32, 0x21110001));
        auto& shared_layer = d.layers[0];
        a = decode_vector_paint_archive(shared_layer);
        a.faces[0].value.flags = 2;
        a.faces[0].value.color = 0;
        a.faces[0].value.material = 0;
        gradient = decode_vector_gradation(a.gradations[0].value);
        gradient.faces = {0, 1};
        a.gradations[0].value = encode_vector_gradation(gradient);
        Writer color, grad;
        color.i32(0);
        color.i32(0);
        color.i32(0);
        color.u8(0xbe);
        grad.i32(2);
        grad.i32(0);
        grad.i32(1);
        grad.i32(1);
        grad.i32(0);
        grad.i32(0);
        grad.u8(0xbf);
        shared_layer.planes[1].specific = color.data;
        shared_layer.planes[2].specific = grad.data;
        shared_layer.specific = encode_vector_paint_archive(a);
        a = decode_vector_paint_archive(shared_layer);
        b = ledger(shared_layer, a);
        b.refs = refs;
        const auto shared_before = encode_vector_paint_archive(a);
        bounded = false;
        try {
            const auto shared = run(shared_layer, a, b, {0, 2}, SelectionLayerState::FullPlane);
            check(shared.erased_faces == 2 && shared.erased_lines == 1,
                  "shared material Face-first deletion and original LC retirement");
        } catch (const std::length_error&) {
            bounded = true;
        }
        check(bounded == (refs == UINT64_MAX - 5),
              "each shared-material prefix uses its current shrinking raw backlink list");
        if (bounded)
            check(encode_vector_paint_archive(a) == shared_before,
                  "second shared-material prefix peak preflight preserves original graph");
    }
}

void full_corners() {
    namespace f = combined_clear_full_fixture;
    for (bool multiple : {false, true})
        for (bool repeated : {false, true})
            for (bool side : {false, true}) {
                auto d = decode_cel(f::fixture(32, 0x21110001, f::Case::FullSoft, false, multiple, false, -2, 0, side,
                                               false, repeated));
                auto& l = d.layers[0];
                auto a = decode_vector_paint_archive(l);
                auto b = ledger(l, a);
                const auto result =
                    run(l, a, b, multiple ? std::vector<std::size_t>{0, 1, 4} : std::vector<std::size_t>{0, 1},
                        SelectionLayerState::FullPlane);
                check(result.erased_lines == (multiple ? 2u : 1u) && result.erased_faces == 1,
                      "Full repeated pointers soft-release each original LC once");
                l.specific = encode_vector_paint_archive(a);
                complete(d,
                         retas_test::raw_vector_fixture::live_document(f::fixture(
                             32, 0x21110001, f::Case::FullSoft, true, multiple, false, -2, 0, side, false, repeated)));
            }
    auto d = decode_cel(f::fixture(32, 0x21110001, f::Case::EmptyLC, false));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    auto b = ledger(l, a);
    const auto result = run(l, a, b, {0, 1}, SelectionLayerState::FullPlane);
    check(!result.erased_lines && result.erased_faces == 1 && a.base.lines.size() == 1 &&
              a.base.lines[0].value.members.empty(),
          "Full keeps native empty LC and sets child scope");
    l.specific = encode_vector_paint_archive(a);
    complete(d, retas_test::raw_vector_fixture::live_document(f::fixture(32, 0x21110001, f::Case::EmptyLC, true)));
}

void split_counter() {
    namespace f = combined_clear_middle_fixture;
    for (bool reuse : {false, true}) {
        auto d = decode_cel(f::source(32));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        // Same closed hole, a different physical first pointer: MC5 detaches
        // first and creates fresh LC1; MC6/7 subsequently retire LC1, then MC4
        // retires original LC0. Only original LC0 contributes to the count.
        auto& members = a.loops[1].value.members;
        std::rotate(members.begin(), members.begin() + 1, members.end());
        if (reuse) {
            constexpr std::array<std::array<int, 2>, 4> xy{{{64, 180}, {96, 180}, {128, 180}, {160, 200}}};
            for (int i = 0; i < 4; ++i) {
                VectorVertex v;
                v.x = xy[i][0];
                v.y = xy[i][1];
                if (i < 3)
                    v.subcurves.push_back(9 + i);
                if (i)
                    v.subcurves.push_back(8 + i);
                a.base.vertices.push_back({9 + i, v, {}});
                a.border.vertices.push_back(9 + i);
            }
            for (int i = 0; i < 3; ++i) {
                const int id = 9 + i;
                VectorSubcurve sc;
                sc.vertex_a = id;
                sc.vertex_b = id + 1;
                sc.control_x = (xy[i][0] + xy[i + 1][0]) / 2;
                sc.control_y = (xy[i][1] + xy[i + 1][1]) / 2;
                sc.model = id;
                a.base.subcurves.push_back({id, sc, {}});
                VectorModelCurve mc;
                mc.subcurves = {id};
                mc.flags = 0x43;
                mc.line = 2;
                mc.target_kinds = {0, 0};
                mc.targets = {2, 2};
                mc.crosspoints = {-1, -1};
                mc.scalars = {xy[i][0],     xy[i][1],     xy[i + 1][0] + 1,  xy[i + 1][1] + 1,
                              xy[i][0] - 9, xy[i][1] - 9, xy[i + 1][0] + 10, xy[i + 1][1] + 10};
                a.base.models.push_back({id, mc, {}});
                a.border.models.push_back(id);
            }
            VectorLine line;
            line.members = {{9, 1}, {10, 1}, {11, 1}};
            line.half_width_bits = 0x41000000;
            line.color = 0xffffffff00000000ull;
            line.archived_bounds = {55, 171, 170, 210};
            a.base.lines.push_back({2, line, {}});
            VectorArchiveLoop hole;
            hole.region = 0;
            hole.archived_bounds = {64, 180, 161, 201};
            hole.members = {{10, 1}, {11, 1}, {11, 0}, {10, 0}, {9, 0}, {9, 1}};
            a.loops.push_back({2, hole, {}});
            a.regions[0].value.holes.push_back(2);
            a.base.high_water[0] = 12;
            a.base.high_water[2] = a.base.high_water[3] = 11;
            a.base.high_water[5] = 2;
            a.face_high_water[0] = 2;
            Writer list;
            list.i32(2);
            list.i32(0);
            list.i32(2);
            list.u8(0xc7);
            l.planes[0].specific = list.data;
        }
        l.specific = encode_vector_paint_archive(a);
        a = decode_vector_paint_archive(l);
        auto b = ledger(l, a);
        RegionSelection selection;
        selection.state = SelectionLayerState::Rectangle;
        selection.bounds = {2, 2, 12, 12};
        auto native = vector_selection_detail::prepare(selection, l.common, 144, b.storage, {b.work, {}});
        const auto result = run(l, a, b, {0}, selection.state, 0x301, &native);
        check(result.performed && result.erased_lines == (reuse ? 2u : 1u) && !result.erased_faces,
              "fresh split retirement does not double count original LC");
        check(a.base.lines.empty(), "original and fresh split LC both retire");
        l.specific = encode_vector_paint_archive(a);
        check(encode_cel(decode_cel(encode_cel(d))) == retas_test::load_expectation::from_document(d),
              "counter discriminator saves and reopens");
    }
}

void allocation_failures() {
    namespace f = combined_clear_marked_fixture;
    for (int route = 0; route < 4; ++route) {
        auto source = decode_cel(route == 2   ? combined_clear_middle_fixture::source(32)
                                 : route == 3 ? combined_clear_full_fixture::source(32, 0x21110001)
                                              : f::fixture({6, false, true, true, 32, 0x21110001}, false));
        source.layers[0].runtime_vector_high_water[4] = 8;
        source.layers[0].runtime_vector_high_water[5] = 8;
        const auto unchanged = encode_cel(source);
        auto original = decode_vector_paint_archive(source.layers[0]);
        auto initial = ledger(source.layers[0], original);
        RegionSelection selection;
        selection.state = SelectionLayerState::Rectangle;
        selection.bounds = {6, 5, 2, 2};
        std::optional<vector_selection_detail::FrozenNativeSelection> native;
        if (route == 2)
            native = vector_selection_detail::prepare(selection, source.layers[0].common, 144, initial.storage,
                                                      {initial.work, {}});
        const auto state = route == 0                   ? SelectionLayerState::Cleared
                           : (route == 1 || route == 3) ? SelectionLayerState::FullPlane
                                                        : selection.state;
        const unsigned flags = route == 2 ? 0x301 : 0x300;
        const std::vector<std::size_t> planes = route == 2   ? std::vector<std::size_t>{0}
                                                : route == 3 ? std::vector<std::size_t>{0, 1, 2}
                                                             : std::vector<std::size_t>{0, 1};
        auto candidate = source;
        auto a = original;
        auto b = initial;
        allocation_hook::seen = 0;
        allocation_hook::fail = -1;
        allocation_hook::active = true;
        try {
            (void)run(candidate.layers[0], a, b, planes, state, flags, native ? &*native : nullptr);
        } catch (...) {
            allocation_hook::active = false;
            throw;
        }
        allocation_hook::active = false;
        const auto count = allocation_hook::seen;
        check(count > 0, "actual operation allocations recorded");
        for (bool cancel : {false, true})
            for (long point = 0; point < count; ++point) {
                auto attempt = source;
                auto graph = original;
                auto resources = initial;
                std::stop_source stop;
                allocation_hook::seen = 0;
                allocation_hook::fail = point;
                allocation_hook::cancel = cancel ? &stop : nullptr;
                allocation_hook::active = true;
                bool failed = false;
                try {
                    (void)run(attempt.layers[0], graph, resources, planes, state, flags, native ? &*native : nullptr,
                              stop.get_token());
                } catch (const std::bad_alloc&) {
                    failed = !cancel;
                } catch (const std::runtime_error&) {
                    failed = cancel;
                } catch (...) {
                    allocation_hook::active = false;
                    allocation_hook::cancel = nullptr;
                    throw;
                }
                allocation_hook::active = false;
                allocation_hook::cancel = nullptr;
                if (!failed)
                    std::cerr << "allocation route=" << route << " cancel=" << cancel << " point=" << point
                              << " seen=" << allocation_hook::seen << "\n";
                check(failed, "every actual allocation failure/cancellation rejects candidate");
                check(encode_cel(source) == unchanged, "private failed candidate never changes published document");
            }
        allocation_hook::fail = -1;
        std::cout << "allocation route" << route << " swept " << count << " badalloc and stop points\n";
    }
}

}  // namespace
int main(int argc, char** argv) {
    try {
        if (argc > 1 && std::string_view(argv[1]) == "cp")
            existing_corners();
        else if (argc > 1 && std::string_view(argv[1]) == "middle")
            middle();
        else if (argc > 1) {
            mask_and_cache();
            admission_and_limits();
            full_corners();
            split_counter();
            allocation_failures();
        } else {
            marked();
            full();
            spatial_empty();
            middle();
            mask_and_cache();
            admission_and_limits();
            full_corners();
            split_counter();
            allocation_failures();
        }
        std::cout << "PASS " << checks << " combined Clear checks\n";
    } catch (const std::exception& e) {
        allocation_hook::active = false;
        std::cerr << "FAIL: " << e.what() << '\n';
        return 1;
    }
}
