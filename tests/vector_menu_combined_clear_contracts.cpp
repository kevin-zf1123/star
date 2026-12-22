#include "vector_load_expectations.hpp"
#include "vector_clear_history_expectations.hpp"
#include "retas/vector_clear_menu.hpp"
#include "vector_combined_clear_marked_fixture.hpp"
#include "vector_combined_clear_full_fixture.hpp"
#include "vector_combined_clear_spatial_fixture.hpp"
#include "vector_combined_clear_middle_fixture.hpp"
#include "../src/document/modal_document_guard.hpp"
#include "../src/vector/vector_tool_selection.hpp"
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <new>
#include <optional>
#include <source_location>

namespace allocation_watch {
bool active{}, fired{};
std::size_t count{}, at{}, bytes{};
int action{};
std::stop_source* stop{};
retas::Document* live{};
retas::BinaryMask* mask{};
}  // namespace allocation_watch
void* operator new(std::size_t n) {
    using namespace allocation_watch;
    const bool selected = active && ((at && ++count == at) || (bytes && n == bytes));
    if (selected) {
        bytes = 0;
        fired = true;
        if (action == 1)
            throw std::bad_alloc();
        if (action == 2) {
            live->data.preview[0] ^= 1;
            live->data.layers[0].runtime_vector_high_water[5] = 777;
        } else if (action == 4) {
            live->data.layers[0].runtime_vector_high_water[5] = 777;
        } else if (action == 3) {
            const auto before = mask->test(4, 4);
            mask->set(4, 4, !before);
            mask->set(4, 4, before);
        } else if (stop)
            stop->request_stop();
    }
    if (auto p = std::malloc(n ? n : 1))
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
namespace {
using namespace retas;
namespace m = combined_clear_marked_fixture;
namespace f = combined_clear_full_fixture;
namespace s = combined_clear_spatial_fixture;
std::size_t checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
DocumentData normalized(DocumentData wanted, const DocumentData& source) {
    wanted.original = source.original;
    wanted.original_content = source.original_content;
    for (std::size_t i = 0; i < wanted.layers.size(); ++i) {
        wanted.layers[i].opaque_record = source.layers[i].opaque_record;
        for (std::size_t j = 0; j < wanted.layers[i].planes.size(); ++j)
            wanted.layers[i].planes[j].opaque_record = source.layers[i].planes[j].opaque_record;
    }
    return wanted;
}
void complete(const DocumentData& actual, const DocumentData& wanted) {
    check(encode_cel(actual) == encode_cel(wanted), "independent complete combined public CEL");
    if (!modal_detail::data_same(actual, wanted)) {
        clear_history_expectation::difference(actual, wanted);
        for (std::size_t i = 0; i < 12; ++i)
            if (actual.layers[0].runtime_vector_high_water[i] != wanted.layers[0].runtime_vector_high_water[i])
                std::cerr << " H[" << i << "] actual=" << actual.layers[0].runtime_vector_high_water[i].value_or(-999)
                          << " wanted=" << wanted.layers[0].runtime_vector_high_water[i].value_or(-999) << '\n';
    }
    check(modal_detail::data_same(actual, wanted),
          "independent complete combined public payload and twelve runtime H lanes");
    const auto reopened = decode_cel(encode_cel(actual));
    check(encode_cel(reopened) == retas_test::load_expectation::file(encode_cel(wanted)),
          "combined public complete CEL reopens with native load allocator reconstruction");
    check(!actual.has_unrendered_content() && !wanted.has_unrendered_content() && !reopened.has_unrendered_content(),
          "complete combined graphs are admitted by the normal stored consumer");
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth), again = reopened.composite(depth), gold = wanted.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                check(image.pixel(x, y) == gold.pixel(x, y) && again.pixel(x, y) == gold.pixel(x, y),
                      "combined complete normal and reopened RGBA from independent wanted graph");
    }
}
struct Expected {
    bool performed;
    std::uint64_t faces, lines;
    VectorBounds changed, context;
};
void result(const VectorClearMenuResult& out, const Expected& expected, bool history) {
    if (!out.error.empty())
        std::cerr << out.error << '\n';
    check(out.handled && !out.cancelled && !out.stale && out.performed == expected.performed &&
              out.erased_faces == expected.faces && out.erased_lines == expected.lines && out.history_required &&
              out.history_recorded == history,
          "combined public native BOOL, original identities and one Paint history");
    if (out.immediate_dirty != expected.changed || out.context_dirty != expected.context)
        std::cerr << " damage actual=" << out.immediate_dirty.left << "," << out.immediate_dirty.top << ","
                  << out.immediate_dirty.right << "," << out.immediate_dirty.bottom
                  << " context=" << out.context_dirty.left << "," << out.context_dirty.top << ","
                  << out.context_dirty.right << "," << out.context_dirty.bottom
                  << " wantedcontext=" << expected.context.left << "," << expected.context.top << ","
                  << expected.context.right << "," << expected.context.bottom << '\n';
    check(out.immediate_dirty == expected.changed && out.context_dirty == expected.context,
          "combined public distinct damage channels");
    Rect wanted_damage;
    if (expected.context == VectorBounds{32, 32, 225, 225})
        wanted_damage = {2, 2, 13, 13};
    else if (expected.context == VectorBounds{55, 87, 202, 106})
        wanted_damage = {3, 5, 10, 2};
    else if (expected.context == VectorBounds{64, 64, 129, 129})
        wanted_damage = {4, 4, 5, 5};
    else if (expected.context == VectorBounds{16, 16, 113, 113})
        wanted_damage = {1, 1, 7, 7};
    else
        check(expected.context == VectorBounds{},
              "public fixture damage has an independently declared raster footprint");
    check(out.document_damage == wanted_damage, "combined public document damage matches independent pixel rectangle");
}
void exercise(const DocumentData& source, DocumentData wanted, unsigned flags, const RegionSelection& selection,
              const Expected& expected, const FrozenVectorToolSelection* packet = nullptr,
              const std::source_location& caller = std::source_location::current()) {
    const char* phase = "direct";
    struct Trace {
        const char*& phase;
        unsigned line;
        ~Trace() {
            if (std::uncaught_exceptions())
                std::cerr << "combined caller " << line << " phase " << phase << "\n";
        }
    } trace{phase, caller.line()};
    wanted = normalized(std::move(wanted), source);
    if (!modal_detail::data_same(source, wanted))
        clear_history_expectation::published_headers(wanted, source);
    const VectorClearMenuOptions options{flags, true};
    check(packet ? can_clear_vector_menu(source, options, selection, *packet)
                 : can_clear_vector_menu(source, options, selection),
          "combined public query admits active Pure or Paint");
    auto direct = source;
    const auto out = packet ? apply_vector_clear_menu(direct, options, selection, *packet)
                            : apply_vector_clear_menu(direct, options, selection);
    result(out, expected, false);
    check(out.storage_changed == !modal_detail::data_same(source, wanted),
          "combined stored changes include scope markers and runtime cursors");
    complete(direct, wanted);
    Document doc(source);
    doc.set_region_selection(selection);
    doc.transact(
        "combined old Redo", [](DocumentData& d) { d.trailing.push_back(0xe7); }, HistorySelection::PreserveCurrent);
    doc.undo();
    const auto generation = doc.state_generation(), sg = doc.region_selection_generation(),
               fg = doc.floating_selection_generation(), gg = doc.grid_generation(), guide = doc.guide_generation();
    const auto done = [&] {
        if (packet) {
            VectorClearMenuSession session(doc, options, *packet);
            return session.finish();
        }
        VectorClearMenuSession session(doc, options);
        return session.finish();
    }();
    result(done, expected, true);
    check(doc.state_generation() == generation + 1 && doc.region_selection_generation() == sg &&
              doc.floating_selection_generation() == fg && doc.grid_generation() == gg &&
              doc.guide_generation() == guide && doc.region_selection == selection && doc.can_undo() && !doc.can_redo(),
          "combined one publication preserves selection identity and unrelated generations");
    complete(doc.data, wanted);
    phase = "oracle";
    const auto scope =
        clear_history_expectation::scope(source, wanted, selection.state == SelectionLayerState::FullPlane,
                                         expected.context, false, {}, !modal_detail::data_same(source, wanted));
    const auto undo = clear_history_expectation::replay(source, wanted, scope);
    const auto redo = clear_history_expectation::replay(wanted, undo, scope);
    phase = "undo";
    doc.undo();
    complete(doc.data, undo);
    check(!doc.can_undo() && doc.can_redo(), "combined one typed Undo owns one history item");
    phase = "redo";
    doc.redo();
    complete(doc.data, redo);
    Document execution(source);
    execution.set_region_selection(selection);
    const auto executed =
        packet ? execute_vector_clear_menu(execution, options, *packet) : execute_vector_clear_menu(execution, options);
    result(executed, expected, true);
    check(modal_detail::data_same(execution.data, wanted),
          "combined execute matches independent complete Session result");
}
void marked() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (bool face_mark : {false, true})
                    for (bool paint_selected : {false, true})
                        for (unsigned marks : {0u, 1u, 5u, 10u, 15u})
                            for (unsigned flags : {0x300u, 0x304u, 0x310u, 0x314u})
                                for (int active : {0, 1}) {
                                    m::Settings settings{marks, reverse, false, false, depth, alias};
                                    auto source = decode_cel(m::fixture(settings, false, face_mark, paint_selected));
                                    auto wanted = decode_cel(m::fixture(settings, true, face_mark, paint_selected));
                                    source.layers[0].current_plane = wanted.layers[0].current_plane = active;
                                    if (marks) {
                                        wanted.layers[0].runtime_vector_high_water[5] =
                                            m::high_water(settings, true)[5];
                                        if (!m::endpoints(settings).empty())
                                            wanted.layers[0].runtime_vector_high_water[4] =
                                                int(m::endpoints(settings).size() - 1);
                                    }
                                    const bool face = face_mark && paint_selected;
                                    if (face)
                                        wanted.layers[0].runtime_vector_high_water[8] = -1;
                                    const auto bounds = face    ? VectorBounds{32, 32, 225, 225}
                                                        : marks ? VectorBounds{55, 87, 202, 106}
                                                                : VectorBounds{};
                                    exercise(source, wanted, flags, {},
                                             Expected{face || bool(marks), unsigned(face), unsigned(marks != 0), bounds,
                                                      bounds});
                                }
}
void marked_corners_and_warm() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool reverse : {false, true})
                for (bool existing : {false, true})
                    for (bool warm : {false, true})
                        for (unsigned marks : {1u, 6u, 15u})
                            for (unsigned flags : {0x300u, 0x314u}) {
                                m::Settings settings{marks, reverse, warm, existing, depth, alias};
                                auto source = decode_cel(m::fixture(settings, false));
                                auto wanted = decode_cel(m::fixture(settings, true));
                                if (warm) {
                                    source.layers[0].runtime_vector_high_water[4] = 8;
                                    source.layers[0].runtime_vector_high_water[5] = 8;
                                    wanted.layers[0].runtime_vector_high_water[4] = 8;
                                }
                                wanted.layers[0].runtime_vector_high_water[5] = m::high_water(settings, true)[5];
                                if (!existing && !m::endpoints(settings).empty())
                                    wanted.layers[0].runtime_vector_high_water[4] = m::high_water(settings, true)[4];
                                wanted.layers[0].runtime_vector_high_water[8] = -1;
                                exercise(source, wanted, flags, {},
                                         {true, 1, 1, {32, 32, 225, 225}, {32, 32, 225, 225}});
                            }
}
void full() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x300u, 0x301u, 0x304u, 0x305u, 0x310u, 0x311u, 0x314u, 0x315u})
                for (int active : {0, 1}) {
                    auto source = decode_cel(f::source(depth, alias)), wanted = decode_cel(f::want(depth, alias));
                    source.layers[0].current_plane = wanted.layers[0].current_plane = active;
                    wanted.layers[0].runtime_vector_high_water[5] = -1;
                    wanted.layers[0].runtime_vector_high_water[8] = 2;
                    exercise(source, wanted, flags, full_selection(16, 16),
                             {true, 1, 1, {32, 32, 225, 225}, {32, 32, 225, 225}});
                }
}
RegionSelection rectangle_mask() {
    auto selection = rectangle_selection({4, 4, 4, 4}, {}, {16, 16});
    selection.state = SelectionLayerState::Mask;
    auto mask = std::make_shared<BinaryMask>(16, 16);
    for (int y = 4; y < 8; ++y)
        for (int x = 4; x < 8; ++x)
            mask->set(x, y);
    selection.mask = mask;
    return selection;
}
Layer empty_cache() {
    auto owner = decode_cel(s::empty(1, 0x21110001)).layers[0];
    owner.family = 0x20800000;
    owner.common.depth = 1;
    owner.planes.erase(owner.planes.begin());
    owner.current_plane = 0;
    return owner;
}
void spatial() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u})
                for (int state : {2, 3}) {
                    const auto source = decode_cel(s::empty(depth, alias));
                    auto wanted = decode_cel(s::empty(depth, alias, true));
                    for (auto [slot, value] :
                         std::array<std::pair<unsigned, int>, 5>{{{0, 3}, {2, 3}, {3, 3}, {6, -1}, {7, 2}}})
                        wanted.layers[0].runtime_vector_high_water[slot] = value;
                    const auto selection =
                        state == 2 ? rectangle_selection({4, 4, 4, 4}, {}, {16, 16}) : rectangle_mask();
                    exercise(source, state == 2 ? wanted : source, flags, selection,
                             {false, 0, 0, {}, state == 2 ? VectorBounds{64, 64, 129, 129} : VectorBounds{}});
                    const auto packet = prepare_vector_tool_selection(selection, source.layers[0].common, 144);
                    exercise(source, state == 2 ? wanted : source, flags, selection,
                             {false, 0, 0, {}, state == 2 ? VectorBounds{64, 64, 129, 129} : VectorBounds{}}, &packet);
                }
}
// The native32/200 seven-pixel contour has three curved spans, with the
// duplicate closing Vertex welded before copying. These expected empty-pool
// cursor bytes are authored directly; no Clear, editor or cache helper derives
// the expected output graph.
DocumentData empty_mask_wanted(int depth, unsigned alias) {
    auto wanted = decode_cel(s::empty(depth, alias, true));
    Reader owner(wanted.layers[0].specific);
    auto core = owner.section();
    auto old_h = core.section();
    Writer high;
    for (int n : {2, -1, 2, 2, -1, -1})
        high.i32(n);
    (void)old_h.take(24);
    high.raw(old_h.take(old_h.remaining()));
    Writer rewritten;
    rewritten.section(high.data);
    rewritten.raw(core.take(core.remaining()));
    Writer leaf;
    leaf.section(rewritten.data);
    leaf.raw(owner.take(owner.remaining()));
    wanted.layers[0].specific = leaf.data;
    for (auto [slot, value] : std::array<std::pair<unsigned, int>, 5>{{{0, 2}, {2, 2}, {3, 2}, {6, -1}, {7, 2}}})
        wanted.layers[0].runtime_vector_high_water[slot] = value;
    return wanted;
}
void positive_mask() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
                const auto source = decode_cel(s::empty(depth, alias));
                const auto wanted = empty_mask_wanted(depth, alias);
                RegionSelection selected = rectangle_selection({1, 1, 7, 7}, {}, {16, 16});
                selected.state = SelectionLayerState::Mask;
                auto mask = std::make_shared<BinaryMask>(16, 16);
                for (int y = 1; y < 8; ++y)
                    for (int x = 1; x < 8; ++x)
                        mask->set(x, y);
                selected.mask = mask;
                const Expected expected{false, 0, 0, {}, {16, 16, 113, 113}};
                exercise(source, wanted, flags, selected, expected);
                const auto packet = prepare_vector_tool_selection(selected, source.layers[0].common, 144);
                check(packet.available(), "native seven-pixel actual mask yields a real indication");
                exercise(source, wanted, flags, selected, expected, &packet);
                std::uint64_t storage{}, work{};
                const auto native =
                    vector_selection_detail::prepare(selected, source.layers[0].common, 144, storage, {work, {}});
                const auto& archive = native.archive();
                check(archive.base.vertices.size() == 3 && archive.base.subcurves.size() == 3 &&
                          archive.base.models.size() == 3,
                      "actual prepared208 closes the independent three-span contour");
                const std::array<std::array<int, 2>, 3> points{{{112, 104}, {24, 112}, {16, 16}}},
                    controls{{{104, 16}, {68, 108}, {20, 64}}};
                for (std::size_t i = 0; i < 3; ++i) {
                    const auto& vertex = archive.base.vertices[i].value;
                    const auto& span = archive.base.subcurves[i].value;
                    if (vertex.x != points[i][0] || vertex.y != points[i][1] || span.control_x != controls[i][0] ||
                        span.control_y != controls[i][1] || span.vertex_a != int(i ? i : 3) ||
                        span.vertex_b != int(i + 1))
                        std::cerr << "cache primitive i=" << i << " V=" << archive.base.vertices[i].index << ":"
                                  << vertex.x << "," << vertex.y << " SC=" << archive.base.subcurves[i].index << ":"
                                  << span.vertex_a << "," << span.vertex_b << " control=" << span.control_x << ","
                                  << span.control_y << '\n';
                    check(vertex.x == points[i][0] && vertex.y == points[i][1] && span.control_x == controls[i][0] &&
                              span.control_y == controls[i][1] && archive.base.vertices[i].index == int(i + 1) &&
                              span.vertex_a == int(i ? i : 3) && span.vertex_b == int(i + 1),
                          "actual208 cache geometry agrees with independent native sampler primitive literals");
                }
                auto cache = native.owner();
                cache.specific = encode_vector_paint_archive(archive);
                const auto wire = cache.specific;
                auto indicated = selected;
                indicated.state = SelectionLayerState::VectorIndicated;
                indicated.bounds = {0, 0, 1, 1};
                indicated.mask = std::make_shared<BinaryMask>(16, 16);
                const auto cached = freeze_cached_vector_tool_selection(cache, {}, indicated);
                exercise(source, wanted, flags, indicated, expected, &cached);
                check(cache.specific == wire,
                      "combined actual4 preserves complete native cache despite unrelated logical mask");
            }
}
void middle() {
    namespace mid = combined_clear_middle_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
                const auto source = decode_cel(mid::source(depth, alias));
                auto wanted = decode_cel(mid::want(depth, alias));
                for (auto [slot, value] : std::array<std::pair<unsigned, int>, 8>{
                         {{0, 12}, {2, 14}, {3, 14}, {4, 2}, {5, 1}, {6, 2}, {7, 5}, {8, 2}}})
                    wanted.layers[0].runtime_vector_high_water[slot] = value;
                const auto selected = rectangle_selection({6, 5, 2, 2}, {}, {16, 16});
                const Expected expected{true, 0, 0, {87, 87, 138, 106}, {32, 32, 225, 225}};
                exercise(source, wanted, flags, selected, expected);
                const auto packet = prepare_vector_tool_selection(selected, source.layers[0].common, 144);
                exercise(source, wanted, flags, selected, expected, &packet);
                std::uint64_t storage{}, work{};
                const auto native =
                    vector_selection_detail::prepare(selected, source.layers[0].common, 144, storage, {work, {}});
                auto cache = native.owner();
                cache.specific = encode_vector_paint_archive(native.archive());
                auto indicated = selected;
                indicated.state = SelectionLayerState::VectorIndicated;
                indicated.bounds = {0, 0, 1, 1};
                indicated.mask = std::make_shared<BinaryMask>(16, 16);
                const auto cached = freeze_cached_vector_tool_selection(cache, {}, indicated);
                exercise(source, wanted, flags, indicated, expected, &cached);
                auto tiny = selected;
                tiny.state = SelectionLayerState::Mask;
                auto bits = std::make_shared<BinaryMask>(16, 16);
                for (int y = 5; y < 7; ++y)
                    for (int x = 6; x < 8; ++x)
                        bits->set(x, y);
                tiny.mask = bits;
                const auto unavailable = prepare_vector_tool_selection(tiny, source.layers[0].common, 144);
                check(!unavailable.available(),
                      "populated native tiny mask is unavailable before spatial Pure detachment");
                exercise(source, source, flags, tiny, {false, 0, 0, {}, {}}, &unavailable);
            }
}
// Joint spatial has independent full graph, allocator, ownership and pixel
// oracles. Entry consistency checks supplement the complete literal target. The rod splits the selected rectangle
// into two painted Regions; both Faces are deleted before Pure detachment.
void joint_spatial_behavior(const DocumentData& actual, const VectorClearMenuResult& out, bool history) {
    if (out.immediate_dirty != VectorBounds{87, 80, 138, 113} || out.context_dirty != VectorBounds{55, 80, 202, 138})
        std::cerr << "joint damage " << out.immediate_dirty.left << ',' << out.immediate_dirty.top << ','
                  << out.immediate_dirty.right << ',' << out.immediate_dirty.bottom << " context "
                  << out.context_dirty.left << ',' << out.context_dirty.top << ',' << out.context_dirty.right << ','
                  << out.context_dirty.bottom << '\n';
    // Empty selected halves merge into R2; red R0 stays separate. Context
    // is the rectangle plus the original LC box, not R0's outer bounds.
    check(out.immediate_dirty == VectorBounds{87, 80, 138, 113} && out.context_dirty == VectorBounds{55, 80, 202, 138},
          "joint spatial damage is the independent union of selected Region halves and MC5 stroke");
    if (!out.handled || out.erased_faces != 2 || out.erased_lines != 0 || out.history_recorded != history)
        std::cerr << "joint spatial handled=" << out.handled << " performed=" << out.performed
                  << " storage=" << out.storage_changed << " faces=" << out.erased_faces
                  << " lines=" << out.erased_lines << " historyRequired=" << out.history_required
                  << " historyRecorded=" << out.history_recorded << " error=" << out.error << '\n';
    check(out.handled && !out.cancelled && !out.stale && out.performed && out.storage_changed &&
              out.erased_faces == 2 && out.erased_lines == 0 && out.history_required && out.history_recorded == history,
          "joint spatial deletes two physical Faces and retains original partial LC with one Paint history");
    const auto archive = decode_vector_paint_archive(actual.layers[0]);
    check(std::ranges::none_of(archive.base.models, [](const auto& row) { return row.index == 5; }),
          "joint spatial independently selected middle MC5 is physically retired");
    check(archive.base.lines.size() == 2, "joint spatial retains exactly original and fresh residual LCs");
    const auto original = std::ranges::find(archive.base.lines, 0, &VectorPoolRecord<VectorLine>::index),
               fresh = std::ranges::find(archive.base.lines, 1, &VectorPoolRecord<VectorLine>::index);
    check(original != archive.base.lines.end() && fresh != archive.base.lines.end() &&
              original->value.members.size() == 1 && original->value.members[0].model == 4 &&
              original->value.members[0].selector == 1 && fresh->value.members.size() == 2 &&
              fresh->value.members[0].model == 6 && fresh->value.members[0].selector == 1 &&
              fresh->value.members[1].model == 7 && fresh->value.members[1].selector == 1,
          "joint spatial independent LC0 prefix and fresh LC1 suffix preserve directed geometry");
    Reader owner_list(actual.layers[0].planes[0].specific);
    check(owner_list.i32() == 2 && owner_list.i32() == 1 && owner_list.i32() == 0,
          "joint spatial independently predicted physical Pure owner order");
    check(!actual.has_unrendered_content(), "joint spatial complete result admits the normal stored consumer");
    // LC0's zero box skips drawing. LC1's kind1/3 profile emits only
    //(128,107),(128,96),(127,84); every width8 body/cap coordinate is
    // conservatively >=117 in x (simple-cap extent8*.1f+2 plus flooring).
    // Its AA2 columns are therefore >=14, while pixel6 resolves12/13.
    // All four Face samples(100/108,84/92) lie inside the cleared rectangle;
    // pixel(3,3) samples52/60 lie inside the red outer, away from every rod.
    for (int depth : {32, 64}) {
        const auto image = actual.composite(depth);
        check(image.pixel(6, 5) == Pixel{} && image.pixel(3, 3) == Pixel::rgba8(255, 0, 0),
              "joint spatial independent transparent interior and untouched red exterior AA2 pixels");
    }
}
struct TemporarySaveDirectory {
    std::filesystem::path path;
    TemporarySaveDirectory() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        for (unsigned attempt = 0; attempt < 64; ++attempt) {
            const auto candidate = std::filesystem::temp_directory_path() /
                                   ("retas-joint-spatial-" + std::to_string(stamp) + "-" + std::to_string(attempt));
            if (std::filesystem::create_directory(candidate)) {
                path = candidate;
                return;
            }
        }
        throw std::runtime_error("Cannot create exclusive joint-spatial save directory");
    }
    ~TemporarySaveDirectory() {
        std::error_code error;
        std::filesystem::remove_all(path, error);
    }
    TemporarySaveDirectory(const TemporarySaveDirectory&) = delete;
    TemporarySaveDirectory& operator=(const TemporarySaveDirectory&) = delete;
};
void joint_spatial() {
    namespace mid = combined_clear_middle_fixture;
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (unsigned flags : {0x301u, 0x315u}) {
                auto source = decode_cel(mid::source(depth, alias));
                source.layers[0].planes[1].common.flags[2] = 1;
                const auto selected = rectangle_selection({6, 5, 2, 2}, {}, {16, 16});
                const VectorClearMenuOptions options{flags, true};
                auto direct = source;
                const auto direct_result = apply_vector_clear_menu(direct, options, selected);
                joint_spatial_behavior(direct, direct_result, false);
                const auto reference = normalized(mid::joint_want(depth, alias), source);
                complete(direct, reference);
                const auto history_scope =
                    clear_history_expectation::scope(source, reference, false, {55, 80, 202, 138});
                const auto expected_undo = clear_history_expectation::replay(source, reference, history_scope),
                           expected_redo = clear_history_expectation::replay(reference, expected_undo, history_scope);
                const auto packet = prepare_vector_tool_selection(selected, source.layers[0].common, 144);
                std::uint64_t storage{}, work{};
                const auto native =
                    vector_selection_detail::prepare(selected, source.layers[0].common, 144, storage, {work, {}});
                auto cache = native.owner();
                cache.specific = encode_vector_paint_archive(native.archive());
                auto indicated = selected;
                indicated.state = SelectionLayerState::VectorIndicated;
                indicated.bounds = {0, 0, 1, 1};
                indicated.mask = std::make_shared<BinaryMask>(16, 16);
                const auto cached = freeze_cached_vector_tool_selection(cache, {}, indicated);
                for (int mode = 0; mode < 3; ++mode) {
                    const auto& selection = mode == 2 ? indicated : selected;
                    const FrozenVectorToolSelection* supplied = mode == 0 ? nullptr : mode == 1 ? &packet : &cached;
                    check(supplied ? can_clear_vector_menu(source, options, selection, *supplied)
                                   : can_clear_vector_menu(source, options, selection),
                          "joint spatial auto/explicit2/actualcached4 public query admits both siblings");
                    auto entry = source;
                    const auto applied = supplied ? apply_vector_clear_menu(entry, options, selection, *supplied)
                                                  : apply_vector_clear_menu(entry, options, selection);
                    joint_spatial_behavior(entry, applied, false);
                    check(modal_detail::data_same(entry, reference) && encode_cel(entry) == encode_cel(reference),
                          "joint spatial direct complete state agrees across entries as consistency evidence");
                    Document doc(source);
                    doc.set_region_selection(selection);
                    doc.transact(
                        "joint spatial old Redo", [](DocumentData& d) { d.trailing.push_back(0xec); },
                        HistorySelection::PreserveCurrent);
                    doc.undo();
                    const auto generation = doc.state_generation(), sg = doc.region_selection_generation();
                    const auto done = [&] {
                        if (supplied) {
                            VectorClearMenuSession session(doc, options, *supplied);
                            return session.finish();
                        }
                        VectorClearMenuSession session(doc, options);
                        return session.finish();
                    }();
                    joint_spatial_behavior(doc.data, done, true);
                    check(
                        modal_detail::data_same(doc.data, reference) && doc.state_generation() == generation + 1 &&
                            doc.region_selection_generation() == sg && doc.region_selection == selection &&
                            doc.can_undo() && !doc.can_redo(),
                        "joint spatial one Session publication preserves actual selection and cross-entry complete state");
                    doc.undo();
                    complete(doc.data, expected_undo);
                    check(!doc.can_undo() && doc.can_redo() && doc.region_selection == selection,
                          "joint spatial typed Undo preserves selection and one history item");
                    doc.redo();
                    complete(doc.data, expected_redo);
                    check(doc.region_selection == selection, "joint spatial typed Redo preserves selection");
                    Document execution(source);
                    execution.set_region_selection(selection);
                    const auto executed = supplied ? execute_vector_clear_menu(execution, options, *supplied)
                                                   : execute_vector_clear_menu(execution, options);
                    joint_spatial_behavior(execution.data, executed, true);
                    check(modal_detail::data_same(execution.data, reference),
                          "joint spatial execute complete-state consistency");
                    const TemporarySaveDirectory directory;
                    const auto path = directory.path / "result.cel";
                    execution.save(path, SavePolicy::LegacyCanonical);
                    const auto wire = read_file(path);
                    std::filesystem::remove(path);
                    const auto reopened = decode_cel(wire);
                    check(encode_cel(reopened) == retas_test::load_expectation::file(wire) &&
                              encode_cel(execution.data) == wire,
                          "joint spatial actual saved complete CEL reopens with independent load fields");
                    joint_spatial_behavior(reopened, executed, true);
                    for (int output_depth : {32, 64}) {
                        const auto saved = execution.data.composite(output_depth),
                                   again = reopened.composite(output_depth);
                        for (int y = 0; y < 16; ++y)
                            for (int x = 0; x < 16; ++x)
                                check(saved.pixel(x, y) == again.pixel(x, y),
                                      "joint spatial complete normal RGBA survives real save and reopen");
                    }
                }
            }
}
void unavailable_and_empty() {
    for (int depth : {32, 64})
        for (unsigned flags : {0x301u, 0x305u, 0x311u, 0x315u}) {
            const auto source = decode_cel(s::empty(depth, 0x21110001));
            for (int mode = 0; mode < 3; ++mode) {
                auto selection = rectangle_selection(mode ? Rect{4, 4, 4, 0} : Rect{4, 4, 0, 4}, {}, {16, 16});
                if (mode == 2) {
                    selection.state = SelectionLayerState::Mask;
                    selection.bounds = {4, 4, 4, 4};
                    selection.mask = std::make_shared<BinaryMask>(16, 16);
                }
                const auto packet = prepare_vector_tool_selection(selection, source.layers[0].common, 144);
                check(!packet.available() && !packet.bypass(), "empty actual converter is unavailable");
                exercise(source, source, flags, selection, {false, 0, 0, {}, {}}, &packet);
            }
            auto indicated = rectangle_selection({0, 0, 1, 1}, {}, {16, 16});
            indicated.state = SelectionLayerState::VectorIndicated;
            const auto cache = empty_cache();
            const auto packet = freeze_cached_vector_tool_selection(cache, {}, indicated);
            check(packet.available(), "real empty native208 cache remains available");
            auto wanted = source;
            wanted.layers[0].runtime_vector_high_water[7] = 0;
            exercise(source, wanted, flags, indicated, {false, 0, 0, {}, {}}, &packet);
            Document missing(source);
            missing.set_region_selection(indicated);
            const auto rejected = execute_vector_clear_menu(missing, {flags, true});
            check(!rejected.handled && !rejected.history_recorded && !missing.can_undo() &&
                      modal_detail::data_same(missing.data, source),
                  "combined actual4 requires native cache");
        }
}
void no_eligible() {
    for (int mode = 0; mode < 3; ++mode) {
        m::Settings settings{0, false, false, false, 64, 0x21110001};
        auto source = decode_cel(m::fixture(settings, false, false, false));
        for (auto& p : source.layers[0].planes) {
            if (mode == 0)
                p.common.flags[2] = 0;
            if (mode == 1)
                p.common.flags[0] = 1;
            if (mode == 2)
                p.common.flags[1] = 0;
        }
        if (mode == 2)
            source.active_plane()->common.flags[1] = 1;
        exercise(source, source, 0x300, {}, {false, 0, 0, {}, {}});
    }
}
void coarse_and_query() {
    const auto source = decode_cel(s::empty(64, 0x21110001));
    for (Rect bounds : {Rect{16, 0, 1, 1}, Rect{-1, 0, 1, 1}, Rect{0, 16, 1, 1}, Rect{0, -1, 1, 1}}) {
        Document doc(source);
        auto selection = rectangle_selection(bounds);
        selection.state = SelectionLayerState::VectorIndicated;
        doc.set_region_selection(selection);
        doc.transact(
            "coarse old Redo", [](DocumentData& d) { d.trailing.push_back(0xee); }, HistorySelection::PreserveCurrent);
        const auto redo = doc.data;
        doc.undo();
        const auto generation = doc.state_generation();
        const auto out = execute_vector_clear_menu(doc, {0x301, true});
        check(out.handled && !out.history_required && !out.history_recorded && !out.storage_changed && !out.performed &&
                  doc.state_generation() == generation + 1 && !doc.can_undo() && doc.can_redo() &&
                  modal_detail::data_same(doc.data, source),
              "combined coarse miss retains content/history while the native command tail publishes one refresh");
        doc.redo();
        check(modal_detail::data_same(doc.data, redo), "combined coarse miss retains executable actual Redo");
    }
    // Select208 now has its own admitted Pure branch; the registry-negative
    // case below uses the distinct unsupported Temp20000100 envelope.
    auto selected = source;
    selected.layers[0].family = 0x20800000;
    const auto before_select = selected;
    check(can_clear_vector_menu(selected, {0x300, true}), "Select208 Pure query has its own admitted route");
    const auto allowed = apply_vector_clear_menu(selected, {0x300, true});
    check(allowed.handled && !allowed.performed && !allowed.history_required &&
              modal_detail::data_same(selected, before_select),
          "empty Select208 Pure route is an exact no-op");
    for (int kind = 0; kind < 7; ++kind) {
        auto input = source;
        VectorClearMenuOptions options{0x300, true};
        if (kind == 0)
            options.runtime_enabled = false;
        if (kind == 1)
            input.layers[0].family = 0x20000100;
        if (kind == 2)
            input.layers[0].common.flags[3] = 0;
        if (kind == 3)
            input.active_plane()->common.opacity_mode = 4;
        if (kind == 4)
            input.layers[0].common.flags[1] = 0;
        if (kind == 5)
            options.application_flags = 0;
        if (kind == 6)
            input.active_plane()->family = 0x40000001;
        check(!can_clear_vector_menu(input, options), "combined query rejects actual unsupported registry conditions");
        const auto before = input;
        const auto out = apply_vector_clear_menu(input, options);
        check(!out.handled && !out.history_required && modal_detail::data_same(input, before),
              "combined rejected query remains atomic");
    }
}
void currency() {
    for (int mutation = 0; mutation < 5; ++mutation) {
        m::Settings settings{5, false, false, false, 64, 0x21110001};
        Document doc(decode_cel(m::fixture(settings, false)));
        doc.set_region_selection(rectangle_mask());
        doc.transact(
            "currency old Redo", [](DocumentData& d) { d.trailing.push_back(0xe8); },
            HistorySelection::PreserveCurrent);
        auto redo = doc.data;
        doc.undo();
        VectorClearMenuSession session(doc, {0x300, true});
        if (mutation == 0)
            doc.data.preview.push_back(0x11);
        if (mutation == 1)
            doc.data.layers[0].runtime_vector_high_water[5] = 777;
        if (mutation == 2)
            doc.data.layers[0].planes[0].suffix.push_back(0x12);
        if (mutation == 3) {
            doc.data.layers[0].current_plane = 1;
            redo.layers[0].current_plane = 1;
        }
        if (mutation == 4)
            doc.set_region_selection({});
        const auto live = modal_detail::frozen(doc.data, {});
        const auto selection = doc.region_selection;
        const auto generation = doc.state_generation(), sg = doc.region_selection_generation();
        const auto out = session.finish();
        check(!out.handled && out.stale && !out.history_recorded && !out.storage_changed &&
                  modal_detail::data_same(doc.data, live) && doc.region_selection == selection &&
                  doc.state_generation() == generation && doc.region_selection_generation() == sg && !doc.can_undo() &&
                  doc.can_redo(),
              "combined Session stale capture preserves all current payload and real old history");
        doc.redo();
        if (!modal_detail::data_same(doc.data, redo))
            std::cerr << "currency mutation=" << mutation << " redoCEL=" << (encode_cel(doc.data) == encode_cel(redo))
                      << " actualplane=" << doc.data.layers[0].current_plane
                      << " wanted=" << redo.layers[0].current_plane << '\n';
        check(modal_detail::data_same(doc.data, redo), "combined stale rejection retains actual Redo");
        check(!session.finish().handled, "combined Session finish consumes failed capture");
    }
    Document doc(decode_cel(s::empty(64, 0x21110001)));
    auto selection = rectangle_mask();
    auto mask = std::make_shared<BinaryMask>(*selection.mask);
    selection.mask = mask;
    doc.set_region_selection(selection);
    const auto packet = prepare_vector_tool_selection(selection, doc.data.layers[0].common, 144);
    VectorClearMenuSession session(doc, {0x301, true}, packet);
    mask->set(4, 4, false);
    mask->set(4, 4, true);
    const auto before = doc.data;
    const auto out = session.finish();
    check(out.stale && !out.handled && !out.history_recorded && modal_detail::data_same(doc.data, before) &&
              doc.region_selection == selection,
          "combined immutable packet rejects actual bit ABA via mask epoch");
    VectorClearMenuSession cancelled(doc, {0x300, true});
    cancelled.cancel();
    check(!cancelled.finish().handled, "combined cancel is terminal without history");
}
void final_allocations() {
    for (int route = 0; route < 3; ++route) {
        const auto source = route == 0   ? decode_cel(m::fixture({5, false, false, false, 32, 0x21110001}, false))
                            : route == 1 ? decode_cel(f::source(32, 0x21110001))
                                         : decode_cel(s::empty(32, 0x21110001));
        const auto selection = route == 1   ? full_selection(16, 16)
                               : route == 2 ? rectangle_selection({4, 4, 4, 4})
                                            : RegionSelection{};
        const unsigned flags = route == 2 ? 0x301 : 0x300;
        const auto run = [&](std::size_t at, int action) {
            Document doc(source);
            doc.set_region_selection(selection);
            doc.transact(
                "failure old Redo", [](DocumentData& d) { d.trailing.push_back(0xe9); },
                HistorySelection::PreserveCurrent);
            const auto redo = doc.data;
            doc.undo();
            auto before = modal_detail::frozen(doc.data, {});
            if (action == 4)
                before.layers[0].runtime_vector_high_water[5] = 777;
            const auto generation = doc.state_generation(), sg = doc.region_selection_generation(),
                       fg = doc.floating_selection_generation(), gg = doc.grid_generation(),
                       guide = doc.guide_generation();
            std::stop_source stop;
            allocation_watch::live = &doc;
            allocation_watch::count = 0;
            allocation_watch::at = at ? at : std::size_t(-1);
            allocation_watch::action = action;
            allocation_watch::stop = &stop;
            allocation_watch::fired = false;
            allocation_watch::active = true;
            const auto out = execute_vector_clear_menu(doc, {flags, true}, stop.get_token());
            allocation_watch::active = false;
            allocation_watch::stop = nullptr;
            allocation_watch::live = nullptr;
            const auto count = allocation_watch::count;
            if (!at)
                check(out.handled && out.history_recorded, "combined measured real allocation baseline succeeds");
            else {
                check(allocation_watch::fired &&
                          (action == 4   ? (!out.handled && out.stale)
                           : action == 1 ? !out.handled
                                         : out.cancelled) &&
                          !out.history_recorded && !out.storage_changed && modal_detail::data_same(doc.data, before) &&
                          doc.state_generation() == generation && doc.region_selection_generation() == sg &&
                          doc.floating_selection_generation() == fg && doc.grid_generation() == gg &&
                          doc.guide_generation() == guide && doc.region_selection == selection && !doc.can_undo() &&
                          doc.can_redo(),
                      "combined stop or bad_alloc at actual final history allocations preserves complete state");
                doc.redo();
                check(modal_detail::data_same(doc.data, redo), "combined final history failure retains actual Redo");
            }
            return count;
        };
        const auto count = run(0, 0);
        check(count >= 5, "combined actual baseline exposes five final allocations");
        for (int action : {0, 1, 4})
            for (std::size_t i = 0; i < 5; ++i)
                run(count - i, action);
    }
}
void capture_reentry() {
    for (int path = 0; path < 3; ++path) {
        Document doc(decode_cel(m::fixture({5, false, false, false, 64, 0x21110001}, false)));
        doc.data.preview.resize(2 * 1024 * 1024, 0x77);
        const auto source = doc.data;
        auto wanted = modal_detail::frozen(source, {});
        wanted.preview[0] ^= 1;
        wanted.layers[0].runtime_vector_high_water[5] = 777;
        doc.transact(
            "capture old Redo", [](DocumentData& d) { d.trailing.push_back(0xea); }, HistorySelection::PreserveCurrent);
        const auto redo = doc.data;
        doc.undo();
        const auto generation = doc.state_generation();
        allocation_watch::active = true;
        allocation_watch::bytes = 2 * 1024 * 1024;
        allocation_watch::at = 0;
        allocation_watch::action = 2;
        allocation_watch::live = &doc;
        allocation_watch::fired = false;
        bool rejected{};
        if (path == 0) {
            const auto out = apply_vector_clear_menu(doc.data, {0x300, true});
            rejected = out.stale && !out.handled && !out.storage_changed;
        } else if (path == 1) {
            try {
                VectorClearMenuSession session(doc, {0x300, true});
                const auto out = session.finish();
                rejected = out.stale && !out.handled;
            } catch (const std::exception&) {
                rejected = true;
            }
        } else {
            const auto out = execute_vector_clear_menu(doc, {0x300, true});
            rejected = out.stale && !out.handled && !out.storage_changed;
        }
        allocation_watch::active = false;
        allocation_watch::bytes = 0;
        allocation_watch::live = nullptr;
        check(allocation_watch::fired && rejected && modal_detail::data_same(doc.data, wanted) &&
                  doc.state_generation() == generation && !doc.can_undo() && doc.can_redo(),
              "combined actual first source clone rejects live H and preview reentry");
        doc.redo();
        check(modal_detail::data_same(doc.data, redo), "combined capture failure preserves executable old Redo");
    }
}
void mask_capture_reentry() {
    for (int path = 0; path < 3; ++path)
        for (bool explicit_packet : {false, true}) {
            Document doc(decode_cel(s::empty(64, 0x21110001)));
            doc.data.preview.resize(2 * 1024 * 1024, 0x77);
            auto selected = rectangle_mask();
            auto mask = std::make_shared<BinaryMask>(*selected.mask);
            selected.mask = mask;
            doc.set_region_selection(selected);
            std::optional<FrozenVectorToolSelection> packet;
            if (explicit_packet)
                packet = prepare_vector_tool_selection(selected, doc.data.layers[0].common, 144);
            doc.transact(
                "mask capture old Redo", [](DocumentData& d) { d.trailing.push_back(0xeb); },
                HistorySelection::PreserveCurrent);
            const auto redo = doc.data;
            doc.undo();
            const auto before = modal_detail::frozen(doc.data, {});
            const auto generation = doc.state_generation(), sg = doc.region_selection_generation(),
                       fg = doc.floating_selection_generation(), gg = doc.grid_generation(),
                       guide = doc.guide_generation(), mg = mask->mutation_generation();
            allocation_watch::active = true;
            allocation_watch::bytes = 2 * 1024 * 1024;
            allocation_watch::at = 0;
            allocation_watch::action = 3;
            allocation_watch::mask = mask.get();
            allocation_watch::fired = false;
            bool rejected{};
            if (path == 0) {
                const auto out = packet
                                     ? apply_vector_clear_menu(doc.data, {0x301, true}, doc.region_selection, *packet)
                                     : apply_vector_clear_menu(doc.data, {0x301, true}, doc.region_selection);
                rejected = out.stale && !out.handled && !out.storage_changed;
            } else if (path == 1) {
                try {
                    const auto out = [&] {
                        if (packet) {
                            VectorClearMenuSession session(doc, {0x301, true}, *packet);
                            return session.finish();
                        }
                        VectorClearMenuSession session(doc, {0x301, true});
                        return session.finish();
                    }();
                    rejected = out.stale && !out.handled;
                } catch (const std::exception&) {
                    rejected = true;
                }
            } else {
                const auto out = packet ? execute_vector_clear_menu(doc, {0x301, true}, *packet)
                                        : execute_vector_clear_menu(doc, {0x301, true});
                rejected = out.stale && !out.handled && !out.storage_changed;
            }
            allocation_watch::active = false;
            allocation_watch::bytes = 0;
            allocation_watch::mask = nullptr;
            check(
                allocation_watch::fired && rejected && mask->mutation_generation() > mg && mask->test(4, 4) &&
                    modal_detail::data_same(doc.data, before) && doc.region_selection == selected &&
                    doc.state_generation() == generation && doc.region_selection_generation() == sg &&
                    doc.floating_selection_generation() == fg && doc.grid_generation() == gg &&
                    doc.guide_generation() == guide && !doc.can_undo() && doc.can_redo(),
                "combined actual auto and explicit first source clone reject immutable mask bit ABA without clobbering current state");
            doc.redo();
            check(modal_detail::data_same(doc.data, redo),
                  "combined mask capture stale rejection retains executable old Redo");
        }
}
}  // namespace
int main() {
    try {
        marked();
        marked_corners_and_warm();
        full();
        spatial();
        positive_mask();
        middle();
        joint_spatial();
        unavailable_and_empty();
        no_eligible();
        coarse_and_query();
        currency();
        final_allocations();
        capture_reentry();
        mask_capture_reentry();
        std::cout << "PASS " << checks << " public combined Clear checks\n";
        return 0;
    } catch (const std::exception& e) {
        allocation_watch::active = false;
        std::cerr << "FAIL " << e.what() << " checks=" << checks << '\n';
        return 1;
    }
}
