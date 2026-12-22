#include "retas/vector_line_selection.hpp"
#include "../src/vector/edit/vector_line_selection.hpp"
#include "../src/tools/vector/vector_eraser_point_trim.hpp"
#include "retas/vector_eraser_tool.hpp"
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-variable"
#endif
#include "vector_line_color_cut_fixture.hpp"
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#include <iostream>
#include <cstdlib>
using namespace retas;
using vector_line_selection_detail::reserve_line_selection_scope;
namespace {
int checks{};
long cancel_after = -1;
std::stop_source* allocation_stop{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
template <class F> void reject(F&& f, const char* why) {
    bool caught{};
    try {
        f();
    } catch (const std::exception&) {
        caught = true;
    }
    check(caught, why);
}
RegionSelection masked(int scale, int state, std::array<int, 2> origin = {9, -5}) {
    RegionSelection s;
    s.state = SelectionLayerState(state);
    s.origin = origin;
    const int x = scale == 1 ? 5 : 29, y = scale == 1 ? 8 : 29;
    s.bounds = {x, y, 8 * scale, 3 * scale};
    s.carrier_size = {64 * scale, 32 * scale};
    auto mask = std::make_shared<BinaryMask>(64 * scale, 32 * scale);
    for (int row = y; row < y + 3 * scale; ++row)
        for (int col = x; col < x + 8 * scale; ++col)
            mask->set(col, row);
    s.mask = mask;
    return s;
}
void scope_literals() {
    for (auto state : {SelectionLayerState::Cleared, SelectionLayerState::FullPlane}) {
        RegionSelection source;
        source.state = state;
        auto packet = prepare_vector_line_selection(source, 144, 144);
        std::uint64_t storage{}, work{};
        auto scope = reserve_line_selection_scope(packet, {INT32_MIN, INT32_MAX}, storage, work);
        check(packet.bypass() && !scope.configured && scope.point({0, 0}, {work, {}}),
              "state0/1 bypass ignores origin delta and actualscope bounds");
    }
    auto source = rectangle_selection({-5, -2, 13, 7}, {9, -5});
    auto packet = prepare_vector_line_selection(source, 144, 0);
    std::uint64_t storage{}, work{};
    auto scope = reserve_line_selection_scope(packet, {6, -4}, storage, work);
    check(scope.bounds == VectorBounds{-32, -48, 176, 64} && scope.offset == std::array<int, 2>{48, -16},
          "native2 unclamped rect adds pixel origin difference before raw16");
    for (int state : {3, 4})
        for (int scale : {1, 4}) {
            auto input = masked(scale, state);
            auto frozen = prepare_vector_line_selection(input, 144, 144 * scale);
            std::uint64_t bytes{}, units{};
            auto scope = reserve_line_selection_scope(frozen, {6, -4}, bytes, units);
            check(scope.forward == 16.0 / scale && scope.inverse == double(scale) / 16 &&
                      scope.offset == std::array<int, 2>{48 / scale, -16 / scale} &&
                      scope.bounds == VectorBounds{128, 112, 256, 160},
                  "actual1x/4x state3/4 literal forward inverse floororigin and mappedclip");
            for (int y = 96; y <= 176; y += 2)
                for (int x = 112; x <= 272; x += 2)
                    check(scope.point({x, y}, {units, {}}) == (x >= 128 && x < 256 && y >= 112 && y < 160),
                          "complete raw grid matches independently mapped active mask");
            check(frozen.matches_source(input, 144) && !frozen.matches_source(input, 72),
                  "carrier witness checks actual document DPI");
        }
    {
        auto input = masked(1, 4, {-2, -3});
        auto frozen = prepare_vector_line_selection(input, 144, 432);
        std::uint64_t bytes{}, units{};
        auto scope = reserve_line_selection_scope(frozen, {0, 0}, bytes, units);
        check(scope.offset == std::array<int, 2>{-11, -16} && scope.bounds == VectorBounds{15, 26, 58, 42},
              "negative origin division profile floors before separately adding extent edge floor");
    }
}
void deep_and_budget() {
    auto mutable_mask = std::make_shared<BinaryMask>(512, 32);
    mutable_mask->set(5, 8);
    mutable_mask->materialize_block(1, 0);
    RegionSelection source;
    source.state = SelectionLayerState::VectorIndicated;
    source.bounds = {0, 0, 16, 16};
    source.mask = mutable_mask;
    source.carrier_size = {512, 32};
    auto packet = prepare_vector_line_selection(source, 144, 144);
    auto copied = std::move(packet);
    check(packet.matches_source(source, 144) && copied.matches_source(source, 144),
          "copy/move expressions keep immutable carriers valid");
    mutable_mask->clear();
    check(packet.source_snapshot().mask->test(5, 8) && packet.source_snapshot().mask->block_present(1, 0) &&
              packet.source_snapshot().mask != source.mask,
          "deep bits and allocated-zero ownership cannot change through mutable input alias");
    source.mask = std::make_shared<const BinaryMask>(*mutable_mask);
    check(!packet.matches_source(source, 144), "different source mask identity invalidates capture");
    std::uint64_t storage{}, work{};
    auto s = reserve_line_selection_scope(packet, {0, 0}, storage, work);
    check(s.mask == packet.source_snapshot().mask.get(), "actualscope borrows frozen carrier lifetime");
    const auto bytes = storage, units = work;
    storage = std::uint64_t(PTRDIFF_MAX) - bytes;
    work = UINT64_MAX - units;
    reserve_line_selection_scope(packet, {0, 0}, storage, work);
    check(storage == std::uint64_t(PTRDIFF_MAX) && work == UINT64_MAX,
          "heldcarrier joins exact remaining operation limits");
    storage = std::uint64_t(PTRDIFF_MAX) - bytes + 1;
    work = 17;
    const auto before = storage;
    reject([&] { reserve_line_selection_scope(packet, {0, 0}, storage, work); }, "one-less heldstorage rejects");
    check(storage == before && work == 17, "failed reservation changes neither ledger");
    storage = 21;
    work = UINT64_MAX;
    reject([&] { reserve_line_selection_scope(packet, {0, 0}, storage, work); }, "exhausted work rejects");
    check(storage == 21 && work == UINT64_MAX, "failed work reserve remains atomic");
    storage = 13;
    work = 19;
    reject([&] { reserve_line_selection_scope(packet, {INT32_MAX, INT32_MIN}, storage, work); },
           "mapped raworigin overflow rejects");
    check(storage == 13 && work == 19, "latecoordinate failure remains atomic");
    reject([&] { reserve_line_selection_scope(packet, {0, 0}, storage, storage); }, "aliased operationledgers reject");
    std::stop_source stop;
    stop.request_stop();
    reject([&] { prepare_vector_line_selection(source, 144, 144, stop.get_token()); },
           "factory cancellation before allocation");
    reject([&] { reserve_line_selection_scope(packet, {0, 0}, storage, work, stop.get_token()); },
           "latebind cancellation before ledger publication");
    check(storage == 13 && work == 19, "stopped reservation remains atomic");
    RegionSelection invalid;
    invalid.state = SelectionLayerState::Mask;
    reject([&] { prepare_vector_line_selection(invalid, 144, 144); }, "mask3 requires real backing");
    invalid.state = SelectionLayerState::VectorIndicated;
    reject([&] { prepare_vector_line_selection(invalid, 144, 144); },
           "state4 requires actual raster backing rather than vectorcache stand-in");
    reject([&] { prepare_vector_line_selection(source, 144, 0); }, "active carrier needs actual positive DPI");
    source.carrier_size = {1, 1};
    reject([&] { prepare_vector_line_selection(source, 144, 144); },
           "explicitcarrier shape must match physical bitmap");
}
DocumentData consume(const DocumentData& source, const FrozenVectorLineSelection& packet) {
    auto d = source;
    auto a = decode_vector_line_archive(d.layers[0]);
    std::uint64_t wire = d.layers[0].specific.size() + d.layers[0].planes[0].specific.size(),
                  nodes = a.vertices.size() + a.models.size() + a.subcurves.size() + a.scales.size() +
                          a.crosspoints.size() + a.lines.size(),
                  refs = 64, storage{}, work{};
    auto scope = reserve_line_selection_scope(packet, {6, -4}, storage, work);
    vector_graph_detail::Editor e(a, nullptr, d.layers[0], 0, wire, nodes, refs, storage, work, {});
    auto result = vector_eraser_detail::erase_point_trim(e, nullptr, 0, {0}, scope, 0);
    check(result.processed_lines == std::vector<int>{0} && e.a.lines.size() == 2,
          "actualPoint primitive consumes rasterScope and retires sourceLC into retained runs");
    d.layers[0].specific = encode_vector_line_archive(a);
    return d;
}
void actual_consumer() {
    for (int depth : {32, 64})
        for (int forward : {0, 1})
            for (int scale : {1, 4})
                for (int state : {2, 3, 4}) {
                    auto source = decode_cel(lcol_oracle::fixture(depth, forward, false));
                    const auto before = encode_cel(source);
                    auto selection = state == 2 ? rectangle_selection({5, 8, 8, 3}, {9, -5}) : masked(scale, state);
                    auto packet = prepare_vector_line_selection(selection, 144, 144 * scale);
                    auto actual = consume(source, packet), reference = source;
                    BinaryMask expected(64 * scale, 32 * scale);
                    for (int y = 7 * scale; y < 10 * scale; ++y)
                        for (int x = 8 * scale; x < 16 * scale; ++x)
                            expected.set(x, y);
                    EraserSettings settings;
                    settings.vector_eraser_type = 0;
                    settings.pattern_raw = state == 2 ? 0 : 1;
                    const auto result = apply_vector_eraser(reference, settings,
                                                            {{8, 7, 8, 3}, state == 2 ? nullptr : &expected, scale});
                    check(result.performed, "independent existing publicPoint producer succeeds");
                    const auto saved = encode_cel(actual);
                    check(
                        saved == encode_cel(reference) && encode_cel(source) == before,
                        "actual boundscope clone/release matches complete independent publicPoint graphwire and immutable source");
                    check(!actual.has_unrendered_content(), "boundscope typed output fully renders");
                    auto rgba = actual.composite(depth), expected_rgba = reference.composite(depth);
                    auto reopened = decode_cel(saved);
                    auto replay = reopened.composite(depth);
                    for (int y = 0; y < 32; ++y)
                        for (int x = 0; x < 64; ++x) {
                            check(rgba.pixel(x, y) == expected_rgba.pixel(x, y),
                                  "actualscope completeRGBA matches nativePoint reference");
                            check(replay.pixel(x, y) == rgba.pixel(x, y), "scope output fullRGBA reopens");
                        }
                    check(encode_cel(reopened) == saved, "scope output retains fullcanonicalCEL");
                }
}
void cancellation() {
    auto original = decode_cel(lcol_oracle::fixture(32, 1, false));
    Document doc(original);
    doc.set_region_selection(rectangle_selection({8, 7, 8, 3}));
    doc.commit(doc.data, "earlier", HistorySelection::PreserveCurrent);
    doc.undo();
    auto source = masked(1, 3);
    const auto before = encode_cel(doc.data);
    const auto selection = doc.region_selection;
    std::stop_source stop;
    bool caught{};
    cancel_after = 1;
    allocation_stop = &stop;
    try {
        prepare_vector_line_selection(source, 144, 144, stop.get_token());
    } catch (const std::runtime_error&) {
        caught = stop.stop_requested();
    }
    cancel_after = -1;
    allocation_stop = nullptr;
    check(caught, "actualdeepmask allocation stop is observed before packet return");
    check(encode_cel(doc.data) == before && doc.region_selection == selection && doc.can_redo() && !doc.can_undo(),
          "cancelledfactory preserves artwork selection and existing redo");
}
}  // namespace
int main() {
    try {
        scope_literals();
        deep_and_budget();
        actual_consumer();
        cancellation();
        std::cout << checks << " vectorLineSelection checks passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "LineSelection failed after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
void* operator new(std::size_t n) {
    if (cancel_after >= 0 && cancel_after-- == 0 && allocation_stop)
        allocation_stop->request_stop();
    if (auto* p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void* operator new[](std::size_t n) {
    return ::operator new(n);
}
void operator delete(void* p) noexcept {
    std::free(p);
}
void operator delete[](void* p) noexcept {
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t) noexcept {
    std::free(p);
}
