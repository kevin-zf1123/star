#include "retas/floating.hpp"
#include "native_live_fixture.hpp"
#include "retas/vector_color_metadata.hpp"
#include "vector_combined_clear_marked_fixture.hpp"
#include "vector_combined_clear_spatial_fixture.hpp"
#include "vector_document_geometry_fixture.hpp"
#include "retas/raster_stroke_pixels.hpp"
#include "../src/tools/vector/vector_eraser_point_trim.hpp"
#include "../src/vector/vector_tool_selection.hpp"
#include <iostream>
#include <cstdlib>
#include <new>

namespace capture_allocation {
std::size_t count{}, after{};
bool counting{};
void (*hook)(){};
long fail = -1;
struct alignas(__STDCPP_DEFAULT_NEW_ALIGNMENT__) Header {
    std::size_t size;
};
}  // namespace capture_allocation
[[gnu::noinline]] void* operator new(std::size_t n) {
    if (capture_allocation::counting)
        ++capture_allocation::count;
    if (auto hook = capture_allocation::hook) {
        if (capture_allocation::after)
            --capture_allocation::after;
        else {
            capture_allocation::hook = nullptr;
            hook();
        }
    }
    if (capture_allocation::fail == 0) {
        capture_allocation::fail = -1;
        throw std::bad_alloc();
    }
    if (capture_allocation::fail > 0)
        --capture_allocation::fail;
    if (void* p = std::malloc(sizeof(capture_allocation::Header) + (n ? n : 1))) {
        auto* h = static_cast<capture_allocation::Header*>(p);
        h->size = n;
        return h + 1;
    }
    throw std::bad_alloc();
}
[[gnu::noinline]] void operator delete(void* p) noexcept {
    if (p)
        std::free(static_cast<capture_allocation::Header*>(p) - 1);
}
[[gnu::noinline]] void* operator new[](std::size_t n) {
    return ::operator new(n);
}
[[gnu::noinline]] void operator delete[](void* p) noexcept {
    ::operator delete(p);
}

namespace {
using namespace retas;
std::size_t checks{};
void check(bool value, const char* why) {
    ++checks;
    if (!value)
        throw std::runtime_error(why);
}
const FloatingPaintSourceHistory& binding(const FloatingCapture& capture, std::size_t index = 0) {
    check(capture.source_history && index < capture.paint_source_history.size(),
          "admitted Paint source owns a history descriptor");
    return capture.paint_source_history[index];
}
DocumentData marked(int depth, unsigned marks = 0, bool face = true, bool paint = true) {
    return decode_cel(
        combined_clear_marked_fixture::fixture({marks, false, false, false, depth, 0x21110001}, false, face, paint));
}
RegionSelection selection(unsigned flags) {
    auto s = rectangle_selection({0, 0, 1, 1});
    s.vector_flags = flags;
    return s;
}
void empty_bindings() {
    for (int depth : {32, 64}) {
        auto data = marked(depth);
        const auto wire = encode_cel(data);
        const auto cut = prepare_live_floating_capture(data, selection(2), false);
        check(!cut.floating && binding(cut).layer == 0 && binding(cut).raw_damage == VectorBounds{},
              "disabled categories keep a nonnull zero raw rectangle");
        check(encode_cel(cut.remainder) == wire && encode_cel(data) == wire,
              "empty binding preserves source and remainder bytes");
        auto full = full_selection(16, 16);
        full.vector_flags = 2;
        const auto whole = prepare_live_floating_capture(data, full, false);
        check(!whole.floating && !binding(whole).raw_damage,
              "FullPlane disabled categories bind a null whole-owner scope");
        for (int gate : {0, 1}) {
            auto hidden = data;
            for (auto& p : hidden.layers[0].planes)
                p.common.flags[gate ? 2 : 1] = 0;
            const auto missed = prepare_live_floating_capture(hidden, selection(0x300), false);
            check(!missed.floating && binding(missed).raw_damage == VectorBounds{},
                  "no eligible child still retains its partial Paint source binding");
            const auto missed_full = prepare_live_floating_capture(hidden, full_selection(16, 16), false);
            check(!missed_full.floating && !binding(missed_full).raw_damage,
                  "no eligible child retains FullPlane binding");
        }
        for (int gate : {0, 1, 2}) {
            auto rejected = data;
            if (gate == 2)
                rejected.layers[0].common.runtime_operable = false;
            else
                rejected.layers[0].common.flags[gate + 1] = 0;
            const auto skipped = prepare_live_floating_capture(rejected, selection(2), false);
            check(!skipped.source_history && skipped.paint_source_history.empty(),
                  "owner visibility, selection and operability precede Paint source binding");
        }
        auto alias = data;
        alias.layers[0].family = 0x20800000;
        check(prepare_live_floating_capture(alias, selection(2), false).paint_source_history.empty(),
              "Select208 does not inherit Paint212 history binding");
        auto bitmap = selection(1);
        data.layers[0].common.flags[3] = 0;
        check(binding(prepare_live_floating_capture(data, bitmap, false)).raw_damage == VectorBounds{},
              "bitmap mode admits unmarked owner with active selection");
        bitmap.bounds = {32, 0, 1, 1};
        check(prepare_live_floating_capture(data, bitmap, false).paint_source_history.empty(),
              "bitmap owner-frame rejection occurs before source binding");
    }
}
void converter_damage() {
    for (int depth : {32, 64}) {
        auto data = decode_cel(combined_clear_spatial_fixture::empty(depth, 0x21110001));
        auto selected = rectangle_selection({4, 4, 4, 4});
        selected.vector_flags = 0x301;
        const auto before = encode_cel(data), wanted = encode_cel(retas_test::live_vector_literal(
                                                  combined_clear_spatial_fixture::empty(depth, 0x21110001, true)));
        const auto cut = prepare_live_floating_capture(data, selected, false);
        check(!cut.floating && binding(cut).raw_damage == VectorBounds{64, 64, 129, 129},
              "false capture retains exact converter raw damage including its exclusive edge");
        check(encode_cel(cut.remainder) == wanted && encode_cel(data) == before,
              "converter-only false capture publishes independent all-pool/H literal and leaves input immutable");
        data.layers[0].common.x = -5;
        data.layers[0].common.y = -7;
        const auto moved = prepare_live_floating_capture(data, selected, false);
        check(binding(moved).raw_damage == VectorBounds{144, 176, 209, 241},
              "history damage uses owner-local raw16 rather than document coordinates");
        // A cached208 packet supplies the real geometry independently of the
        // visible raster indication rectangle used by the Line query adapter.
        auto cached = decode_cel(combined_clear_spatial_fixture::empty(depth, 0x21110001));
        cached.layers[0].family = 0x20800000;
        cached.layers[0].common.depth = 1;
        cached.layers[0].planes.erase(cached.layers[0].planes.begin());
        auto mask = std::make_shared<BinaryMask>(16, 16);
        mask->set(4, 4);
        selected.state = SelectionLayerState::VectorIndicated;
        selected.mask = mask;
        selected.carrier_size = {16, 16};
        selected.vector_cache = std::make_shared<const Layer>(cached.layers[0]);
        const auto empty = prepare_live_floating_capture(data, selected, false);
        check(!empty.floating && binding(empty).raw_damage == VectorBounds{},
              "available empty cached208 does not substitute the raster selection rectangle for history damage");
    }
}
void empty_plane_map() {
    for (int depth : {32, 64})
        for (int gate : {0, 1, 2})
            for (bool state4 : {false, true}) {
                auto data = decode_cel(combined_clear_spatial_fixture::empty(depth, 0x21110001));
                auto wanted =
                    retas_test::live_vector_literal(combined_clear_spatial_fixture::empty(depth, 0x21110001, true));
                for (auto* d : {&data, &wanted}) {
                    if (gate == 2) {
                        d->layers[0].planes.clear();
                        d->layers[0].current_plane = -1;
                    } else
                        for (auto& p : d->layers[0].planes)
                            p.common.flags[gate ? 2 : 1] = 0;
                }
                auto selected = rectangle_selection({4, 4, 4, 4});
                selected.vector_flags = 0x301;
                if (state4) {
                    std::uint64_t storage{}, work{};
                    const auto frozen =
                        vector_selection_detail::prepare(selected, data.layers[0].common, 144, storage, {work, {}});
                    auto cache = frozen.owner();
                    cache.specific = encode_vector_paint_archive(frozen.archive());
                    selected.state = SelectionLayerState::VectorIndicated;
                    selected.vector_cache = std::make_shared<const Layer>(std::move(cache));
                    auto mask = std::make_shared<BinaryMask>(16, 16);
                    mask->set(4, 4);
                    selected.mask = mask;
                    selected.carrier_size = {16, 16};
                }
                const auto before = encode_cel(data);
                const auto cut = prepare_live_floating_capture(data, selected, false);
                check(
                    !cut.floating && binding(cut).raw_damage == VectorBounds{64, 64, 129, 129},
                    "Face bitmap converter executes with hidden, unselected or absent children and an empty PlaneMap");
                check(encode_cel(cut.remainder) == encode_cel(wanted) && encode_cel(data) == before,
                      "empty-map capture preserves the independent converter-only graph/H result and caller state");
            }
}
void face_and_line_damage() {
    for (int depth : {32, 64}) {
        const auto data = marked(depth);
        const auto before = encode_cel(data);
        const auto face = prepare_live_floating_capture(data, selection(0x200), false);
        check(face.floating && binding(face).raw_damage == VectorBounds{32, 32, 225, 225},
              "marked Face deletion contributes its saved embedded outer bounds");
        check(decode_vector_paint_archive(face.remainder.layers[0]).faces.empty() && encode_cel(data) == before,
              "Face capture executes its source cut without mutating input");
        auto line = marked(depth, 6, false, false);
        const auto pure = prepare_live_floating_capture(line, selection(0x100), false);
        check(pure.floating && binding(pure).raw_damage == VectorBounds{55, 87, 202, 106},
              "whole marked Pure capture retains original LC source damage");
        // Stored MC stroke boxes can extend beyond a stale LC cache. Each
        // replacement run must join context+78 before the selected run retires.
        auto archive = decode_vector_paint_archive(line.layers[0]);
        archive.base.lines[0].value.archived_bounds = {80, 90, 170, 100};
        line.layers[0].specific = encode_vector_paint_archive(archive);
        const auto stale = prepare_live_floating_capture(line, selection(0x300), false);
        check(binding(stale).raw_damage == VectorBounds{55, 87, 202, 106},
              "replacement LC caches expand history beyond a stale original cache");
        const auto stale_whole = prepare_live_floating_capture(line, selection(0x100), false);
        check(binding(stale_whole).raw_damage == VectorBounds{80, 90, 170, 100},
              "whole Pure source history excludes the larger recomputed payload cache");
        const auto stale_trim = prepare_live_floating_capture(line, selection(0x110), false);
        check(binding(stale_trim).raw_damage == VectorBounds{55, 87, 202, 106},
              "Pure marked trim includes selected and retained run caches");
        auto point = rectangle_selection({6, 5, 2, 2});
        point.vector_flags = 0x101;
        const auto split = prepare_live_floating_capture(marked(depth, 0, false, false), point, false);
        check(split.floating && binding(split).raw_damage == VectorBounds{55, 87, 202, 106},
              "spatial Pure point extraction carries original and selected-run context damage");
        auto full = full_selection(16, 16);
        full.vector_flags = 0x300;
        const auto all = prepare_live_floating_capture(data, full, false);
        check(all.floating && !binding(all).raw_damage,
              "successful FullPlane uses whole-owner history despite positive worker damage");
    }
}
void pure_routes() {
    for (int depth : {32, 64})
        for (bool reverse : {false, true})
            for (unsigned alias : {0x21110001u, 0x21120001u}) {
                auto data = decode_cel(combined_clear_marked_fixture::fixture({6, reverse, false, false, depth, alias},
                                                                              false, false, false));
                const auto wire = encode_cel(data);
                const auto whole = prepare_live_floating_capture(data, selection(0x100), false);
                const auto source = decode_vector_paint_archive(whole.remainder.layers[0]);
                const auto payload = decode_vector_paint_archive(whole.floating->layers->front());
                check(source.base.lines.empty() && source.base.high_water[5] == -1 &&
                          whole.remainder.layers[0].runtime_vector_high_water[5] == -1,
                      "whole marked Pure capture releases original LC without allocating replacements");
                check(source.base.models.size() == 8 &&
                          std::ranges::all_of(source.base.models, [](const auto& m) { return m.value.line == -1; }),
                      "whole Pure source retirement preserves MC geometry and clears only LC ownership");
                check(payload.base.lines.size() == 1 && payload.base.lines[0].value.members.size() == 4 &&
                          payload.base.models.size() == 4 && payload.base.subcurves.size() == 4 &&
                          payload.base.vertices.size() == 5,
                      "any marked MC captures complete LC including unmarked members through directed conversion");
                check(std::ranges::all_of(payload.base.lines[0].value.members,
                                          [](auto member) { return member.selector == 1; }),
                      "directed payload normalizes every LC member selector");
                check(payload.base.vertices.front().value.x == (reverse ? 192 : 64) &&
                          payload.base.vertices.back().value.x == (reverse ? 64 : 192),
                      "payload geometry follows physical LC direction with carried endpoints");
                check(binding(whole).raw_damage == VectorBounds{55, 87, 202, 106} && encode_cel(data) == wire,
                      "whole Pure capture retains only source history scope and immutable input");
                const auto trim = prepare_live_floating_capture(data, selection(0x110), false);
                const auto retained = decode_vector_paint_archive(trim.remainder.layers[0]);
                const auto selected = decode_vector_paint_archive(trim.floating->layers->front());
                check(retained.base.lines.size() == 2 && retained.base.lines[0].index == 1 &&
                          retained.base.lines[1].index == 3,
                      "marked trim retains two outside LC runs with native sparse identities");
                check(vector_line_plane_references(trim.remainder.layers[0].planes[0]) == std::vector<int>({3, 1}),
                      "first retained run appends while later run inserts before original LC");
                check(retained.base.lines[0].value.members.size() == 1 &&
                          retained.base.lines[1].value.members.size() == 1 && selected.base.lines.size() == 1 &&
                          selected.base.lines[0].value.members.size() == 2,
                      "trim captures only the marked middle MC run");
                check(retained.base.high_water[5] == 3 && trim.remainder.layers[0].runtime_vector_high_water[5] == 3,
                      "trim source H follows actual run allocation and selected LC retirement order");
                const auto restored = decode_cel(encode_cel(trim.remainder));
                check(encode_cel(restored) == encode_cel(trim.remainder) &&
                          binding(trim).raw_damage == VectorBounds{55, 87, 202, 106},
                      "trim remainder survives CEL reopen with exact raw history scope");
            }
    // Exercise the helper's collector before capture retires selected runs.
    // Sparse source7 and S,U,S allocate0/1/2; native owner order is1,2,0.
    auto data = marked(64, 5, false, false);
    auto& layer = data.layers[0];
    auto a = decode_vector_paint_archive(layer);
    auto& line = a.base.lines[0];
    line.index = 7;
    line.value.members.pop_back();
    for (auto& m : a.base.models)
        if (m.value.line == 0)
            m.value.line = m.index == 7 ? -1 : 7;
    a.base.high_water[5] = 7;
    layer.runtime_vector_high_water[5] = 7;
    Writer links;
    links.i32(1);
    links.i32(7);
    layer.planes[0].specific = links.data;
    layer.specific = encode_vector_paint_archive(a);
    const auto sparse = prepare_live_floating_capture(data, selection(0x110), false);
    const auto sparse_source = decode_vector_paint_archive(sparse.remainder.layers[0]);
    check(sparse_source.base.lines.size() == 1 && sparse_source.base.lines[0].index == 1 &&
              sparse_source.base.high_water[5] == 7 && sparse.remainder.layers[0].runtime_vector_high_water[5] == 7,
          "complete sparse trim capture retires selected0/2 in collector order and retains live H7");
    std::uint64_t wire = 4096, nodes = 100, refs = 100, storage{}, work{};
    vector_graph_detail::Editor editor(a.base, &a, layer, vector_graph_detail::BorderOwnerTag{}, wire, nodes, refs,
                                       storage, work, {});
    vector_boundary_detail::Integrator context(editor);
    const auto split = vector_eraser_detail::extract_border_marked_trim(context, 0, 7);
    check(split.selected_lines == std::vector<int>({0, 2}) && split.source_lines == std::vector<int>({1}),
          "marked trim collector preserves physical S,U,S creation order");
    check(vector_line_plane_references(layer.planes[0]) == std::vector<int>({1, 2, 0}) &&
              layer.runtime_vector_high_water[5] == 7,
          "sparse marked trim retains native owner-list order and live high water");
}
void pure_mask() {
    for (int depth : {32, 64})
        for (auto state : {SelectionLayerState::Mask, SelectionLayerState::VectorIndicated}) {
            auto data = marked(depth, 0, true, false);
            auto source = decode_vector_paint_archive(data.layers[0]);
            source.base.models[0].value.flags |= 0x10000u;
            data.layers[0].specific = encode_vector_paint_archive(source);
            const auto before = encode_cel(data);
            auto mask = std::make_shared<BinaryMask>(16, 16);
            for (int y = 5; y < 8; ++y)
                for (int x = 3; x < 14; ++x)
                    mask->set(x, y);
            RegionSelection selected;
            selected.state = state;
            selected.bounds = {3, 5, 11, 3};
            selected.mask = mask;
            selected.carrier_size = {16, 16};
            selected.vector_flags = 0x101;
            const auto cut = prepare_live_floating_capture(data, selected, false);
            const auto payload = decode_vector_paint_archive(cut.floating->layers->front());
            check(payload.base.lines.size() == 1 && payload.base.lines[0].value.members.size() == 4 &&
                      decode_vector_paint_archive(cut.remainder.layers[0]).base.lines.empty(),
                  "Pure point capture keeps the frozen actual mask alive across all queries and mutations");
            const auto remainder = decode_vector_paint_archive(cut.remainder.layers[0]);
            check(std::ranges::none_of(payload.base.models,
                                       [](const auto& m) { return bool(m.value.flags & 0x10000u); }) &&
                      remainder.faces[0].value.flags == source.faces[0].value.flags &&
                      (remainder.base.models[0].value.flags & 0x10000u),
                  "point capture preserves input primitive marks and does not synthesize selected payload flags");
            check(binding(cut).raw_damage == VectorBounds{55, 87, 202, 106} && encode_cel(data) == before &&
                      mask->test(3, 5) && mask->test(13, 7) && !mask->test(0, 0),
                  "Mask and state4 Pure capture preserve exact source scope, input pools and caller mask");
        }
}
void owner_order() {
    auto data = marked(64);
    auto raster = make_document(16, 16).layers[0];
    data.layers.push_back(raster);
    data.layers.push_back(data.layers[0]);
    data.layers[2].common.x = 200;
    const auto cut = prepare_live_floating_capture(data, selection(2), false);
    check(cut.paint_source_history.size() == 2 && binding(cut, 0).layer == 0 && binding(cut, 1).layer == 2,
          "Paint bindings retain source owner order across raster peers and skipped workers");
    check(binding(cut, 0).raw_damage == VectorBounds{} && binding(cut, 1).raw_damage == VectorBounds{},
          "each empty owner retains its own uninflated zero rectangle");
    auto converted = decode_cel(combined_clear_spatial_fixture::empty(64, 0x21110001));
    raster.common.flags[1] = 0;
    converted.layers.push_back(raster);
    converted.layers.push_back(converted.layers[0]);
    converted.layers[2].common.x = 4;
    auto selected = rectangle_selection({4, 4, 4, 4});
    selected.vector_flags = 0x301;
    const auto pair = prepare_live_floating_capture(converted, selected, false);
    check(!pair.floating && pair.paint_source_history.size() == 2 && binding(pair, 0).layer == 0 &&
              binding(pair, 1).layer == 2,
          "converter-only owners map history scopes across a skipped raster peer");
    check(binding(pair, 0).raw_damage == VectorBounds{64, 64, 129, 129} &&
              binding(pair, 1).raw_damage == VectorBounds{0, 64, 65, 129},
          "each Paint owner receives its own translated raw converter scope");
    std::stop_source stopped;
    stopped.request_stop();
    bool rejected{};
    const auto before = encode_cel(data);
    try {
        (void)prepare_live_floating_capture(data, selection(2), false, stopped.get_token());
    } catch (const std::exception&) {
        rejected = true;
    }
    check(rejected && encode_cel(data) == before,
          "cancelled capture exposes neither source edits nor partial descriptor publication");
}
void document_route() {
    for (int depth : {32, 64}) {
        Document document(marked(depth, 6, false, false));
        document.application_vector_selection_flags = 0x100;
        document.set_region_selection(selection(0x100));
        check(document.begin_floating_selection_move("capture whole Pure"), "Document reaches whole Pure capture");
        check(decode_vector_paint_archive(document.data.layers[0]).base.lines.empty() &&
                  decode_vector_paint_archive(document.floating_selection()->layers->front())
                          .base.lines[0]
                          .value.members.size() == 4,
              "Document exposes full admitted LC rather than only marked members");
        document.move_floating_selection(1, 0);
        document.finalize_floating_selection();
        check(!document.has_floating_selection() &&
                  !decode_vector_paint_archive(document.data.layers[0]).base.lines.empty(),
              "ordinary settlement accepts the directed Pure payload");
        document.undo();
        check(document.has_floating_selection() &&
                  decode_vector_paint_archive(document.data.layers[0]).base.lines.empty(),
              "settlement Undo restores the source cut and pending payload");
        document.redo();
        check(!document.has_floating_selection() &&
                  !decode_vector_paint_archive(document.data.layers[0]).base.lines.empty(),
              "settlement Redo restores converted content");
    }
}
void document_capture_history() {
    for (int depth : {32, 64}) {
        Document d(marked(depth, 6, false, false));
        d.application_vector_selection_flags = 0x100;
        d.set_region_selection(selection(0x100));
        check(d.begin_floating_selection_move("capture"), "typed Document capture produces Pure payload");
        d.move_floating_selection(1, 0);
        d.undo();
        check(!d.has_floating_selection() && decode_vector_paint_archive(d.data.layers[0]).base.lines.size() == 1,
              "capture Undo clears Float and restores the source LC");
        const auto restored = decode_vector_paint_archive(d.data.layers[0]);
        check(restored.base.lines[0].value.members.size() == 4,
              "source replay restores all LC members without re-running capture");
        d.redo();
        check(d.has_floating_selection() && d.floating_selection()->delta == std::array<int, 2>{1, 0} &&
                  decode_vector_paint_archive(d.data.layers[0]).base.lines.empty(),
              "capture Redo restores lazy Float offset and source cut");
        auto empty = decode_cel(combined_clear_spatial_fixture::empty(depth, 0x21110001));
        Document converted(empty);
        auto selected = rectangle_selection({4, 4, 4, 4});
        selected.vector_flags = 0x301;
        converted.set_region_selection(selected);
        check(!converted.begin_floating_selection_move("capture"),
              "converter-only capture returns false while recording source history");
        check(decode_vector_paint_archive(converted.data.layers[0]).face_high_water[1] == 2,
              "failed converter capture still changes Region H");
        converted.undo();
        const auto undone = decode_vector_paint_archive(converted.data.layers[0]);
        check(!converted.has_floating_selection() && undone.border.regions == std::vector<int>{0} &&
                  undone.base.models.empty(),
              "false capture Undo restores typed source graph independently of Float presence");
        converted.redo();
        check(!converted.has_floating_selection() &&
                  decode_vector_paint_archive(converted.data.layers[0]).face_high_water[1] == 2,
              "false capture Redo preserves native evolved allocator H");
        auto mixed = empty;
        auto raster = make_document(16, 16, depth).layers[0];
        raster.common.flags[1] = raster.common.flags[2] = 1;
        const Pixel ink{65535, 0, 65535, 65535};
        raster.planes[0].raster->set_pixel(5, 5, ink);
        mixed.layers.push_back(raster);
        Document pair(mixed);
        pair.set_region_selection(selected);
        check(pair.begin_floating_selection_move("capture"),
              "mixed converter and raster sources retain a raster payload");
        pair.data.layers[0].common.name = ascii("live Paint property");
        pair.undo();
        check(!pair.has_floating_selection() && pair.data.layers[1].planes[0].raster->pixel(5, 5) == ink,
              "mixed capture Undo restores raster source and clears Float");
        check(decode_vector_paint_archive(pair.data.layers[0]).border.regions == std::vector<int>{0} &&
                  pair.data.layers[0].common.name == ascii("live Paint property"),
              "mixed source replay restores Paint content while retaining current common properties");
        pair.redo();
        check(pair.has_floating_selection() && pair.data.layers[1].planes[0].raster->pixel(5, 5).a == 0,
              "mixed capture Redo reapplies the independent raster cut");
        Document rejected(marked(depth, 6, false, false));
        rejected.set_region_selection(selection(0x100));
        const auto before = encode_cel(rejected.data);
        const auto generation = rejected.state_generation();
        bool caught{};
        try {
            rejected.begin_floating_selection_move(
                "reject", [](const auto&, const auto&) { throw std::runtime_error("preview rejected"); });
        } catch (const std::exception&) {
            caught = true;
        }
        check(caught && !rejected.has_floating_selection() && rejected.state_generation() == generation &&
                  encode_cel(rejected.data) == before,
              "preview rejection publishes neither typed source edits nor Float");
    }
}
void document_baseline_lifecycle() {
    Document d(marked(64, 6, false, false));
    d.application_vector_selection_flags = 0x101;
    auto full = full_selection(16, 16);
    full.vector_flags = 0x101;
    d.set_region_selection(full);
    check(d.begin_floating_selection_move("first capture"), "FullPlane capture initializes the Document baseline");
    d.undo();
    d.transact("change source LC", [](DocumentData& data) {
        auto a = decode_vector_paint_archive(data.layers[0]);
        a.base.lines[0].value.color = 12345;
        data.layers[0].specific = encode_vector_paint_archive(a);
    });
    check(d.begin_floating_selection_move("second capture"),
          "capture after ordinary content commit uses a refreshed baseline");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color == 12345,
          "capture Undo restores content from the baseline after DocModify");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color != 12345,
          "ordinary full snapshot Undo still restores its prior LC value");
    d.redo();
    check(d.begin_floating_selection_move("after redo"), "capture remains available after full snapshot Redo");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color == 12345,
          "snapshot replay refreshes the baseline used by the next capture");
    std::vector<std::size_t> order;
    for (std::size_t i = d.data.layers[0].planes.size(); i > 0; --i)
        order.push_back(i - 1);
    d.order_planes(0, order, "reverse planes");
    check(d.begin_floating_selection_move("reordered capture"),
          "capture after child order change uses matching baseline children");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color == 12345,
          "child order refresh keeps the correct typed primary");
    d.undo();
    d.redo();
    check(d.begin_floating_selection_move("after child order replay"), "child order Undo/Redo keeps capture admission");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color == 12345,
          "child order replay rebuilds matching baseline content");
}
void document_mixed_dpi_history() {
    for (int depth : {32, 64})
        for (double ratio : {0.5, 1.5, 2.0})
            for (int offset : {-2, 3}) {
                auto data = make_document(16, 16, depth);
                auto& owner = data.layers[0];
                auto& plane = owner.planes[0];
                owner.common.x = offset;
                owner.common.y = offset;
                owner.common.flags[1] = owner.common.flags[2] = plane.common.flags[1] = plane.common.flags[2] = 1;
                plane.common.resolution = owner.common.resolution * ratio;
                plane.common.width = plane.common.height = int(16 * ratio);
                plane.raster = Raster(int(16 * ratio), int(16 * ratio), depth, plane.common.resolution);
                const int p = int(1.5 * ratio);
                const auto ink = Pixel::rgba8(15, 70, 160);
                plane.raster->set_pixel(p, p, ink);
                Document d(std::move(data));
                d.set_region_selection(rectangle_selection({1, 1, 2, 2}, {offset, offset}, {16, 16}));
                check(d.begin_floating_selection_move("mixed DPI capture"),
                      "ordinary raster capture admits a distinct child DPI");
                check(d.data.active_plane()->raster->pixel(p, p).a == 0,
                      "mixed DPI source cut uses scaled owner-local coordinates");
                d.undo();
                check(d.data.active_plane()->raster->pixel(p, p) == ink,
                      "mixed DPI Undo restores every source pixel inside the scaled ROI");
                d.redo();
                check(d.has_floating_selection() && d.data.active_plane()->raster->pixel(p, p).a == 0,
                      "mixed DPI Redo reapplies the same scaled ROI");
            }
}
void ensure_only_source() {
    auto data = marked(32, 6, false, false);
    auto peer = data.layers[0];
    peer.common.runtime_identity += 10000;
    peer.common.flags[3] = 0;
    data.layers.push_back(peer);
    Document d(data);
    d.set_region_selection(selection(2));
    check(!d.begin_floating_selection_move("ensure-only peer"),
          "Paint prelude without categories admits source history but no Float");
    auto a = decode_vector_paint_archive(d.data.layers[0]);
    a.base.lines[0].value.color = 98765;
    d.data.layers[0].specific = encode_vector_paint_archive(a);
    d.application_vector_selection_flags = 0x100;
    d.set_region_selection(selection(0x100));
    check(d.begin_floating_selection_move("after ensure-only peer"), "source after ensure-only owner can be captured");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color == 98765,
          "ensure-only later owner switches the manager so returning source gets a fresh primary");
}
void duplicate_source_identities() {
    auto data = marked(64, 6, false, false);
    data.layers.push_back(data.layers[0]);
    auto graph = decode_vector_paint_archive(data.layers[1]);
    graph.base.lines[0].value.color = 123456;
    data.layers[1].specific = encode_vector_paint_archive(graph);
    Document d(data);
    d.application_vector_selection_flags = 0x101;
    d.set_region_selection(full_selection(16, 16));
    check(d.begin_floating_selection_move("two copied Paint owners"),
          "unchanged layout admits copied source identities");
    d.undo();
    const auto first = decode_vector_paint_archive(d.data.layers[0]),
               second = decode_vector_paint_archive(d.data.layers[1]);
    check(first.base.lines.size() == 1 && second.base.lines.size() == 1 && first.base.lines[0].value.color != 123456 &&
              second.base.lines[0].value.color == 123456,
          "each copied owner binds its own baseline and primary despite equal public identities");
    d.redo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines.empty() &&
              decode_vector_paint_archive(d.data.layers[1]).base.lines.empty(),
          "copied-owner Redo reapplies both independent source cuts");
    d.undo();
    d.order_layers({1, 0}, "swap copied owners");
    d.undo();
    d.redo();
    check(d.begin_floating_selection_move("capture reordered copied owners"),
          "copied owner order replay preserves stable baseline slot scope");
    d.undo();
    check(decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color == 123456 &&
              decode_vector_paint_archive(d.data.layers[1]).base.lines[0].value.color != 123456,
          "reordered copied owners retain their independent primary colors");
}
void scoped_source_history() {
    for (int depth : {1, 2, 8, 16, 24}) {
        auto data = make_document(8, 8);
        auto& owner = data.layers[0];
        auto& plane = owner.planes[0];
        owner.common.flags[2] = plane.common.flags[2] = 1;
        plane.common.depth = depth;
        plane.raster = Raster(8, 8, depth);
        auto& image = *plane.raster;
        auto tile = std::make_shared<Bytes>(image.tile_bytes(), 0);
        constexpr unsigned p = 2 * 256 + 2;
        if (depth <= 2)
            (*tile)[p * depth / 8] = std::uint8_t(((1u << depth) - 1) << (8 - depth - (p * depth) % 8));
        else if (depth == 8)
            (*tile)[p] = 255;
        else if (depth == 16) {
            (*tile)[p * 2] = 255;
            (*tile)[p * 2 + 1] = 31;
        } else {
            (*tile)[p * 3] = 17;
            (*tile)[p * 3 + 1] = 53;
            (*tile)[p * 3 + 2] = 91;
        }
        image.tiles[{0, 0}] = tile;
        const auto ink = raster_stroke_surface_pixel(image, 2, 2);
        Document d(data);
        d.set_region_selection(full_selection(8, 8));
        check(d.begin_floating_selection_move("low depth capture"), "low-depth source retains scoped capture history");
        d.undo();
        check(!d.has_floating_selection() && raster_stroke_surface_pixel(*d.data.active_plane()->raster, 2, 2) == ink,
              "low-depth Undo restores exact source sample");
        d.redo();
        check(d.has_floating_selection() && d.data.active_plane()->raster->tiles.empty(),
              "low-depth Redo restores the FullPlane source cut");
    }
    for (bool extension : {false, true}) {
        auto data =
            extension ? retas_test::vector_shape_selection_fixture() : decode_cel(retas_test::vector_line_fixture());
        if (extension) {
            auto a = decode_vector_shape_archive(data.layers[0]);
            a.paint.gradnodes.clear();
            a.paint.face_high_water[3] = -1;
            data.layers[0].specific = encode_vector_shape_archive(a);
        }
        auto& owner = data.layers[0];
        owner.common.runtime_operable = true;
        owner.common.flags[3] = owner.planes[0].common.flags[3] = 1;
        const auto graph = owner.specific, child = owner.planes[0].specific;
        Document d(data);
        d.application_vector_selection_flags = 0x100;
        d.set_region_selection(full_selection(32, 24));
        check(d.begin_floating_selection_move("scoped vector capture"),
              "Vert and Shape sources enter scoped content history");
        const auto cut = d.data.layers[0].specific;
        d.data.layers[0].common.name = ascii("current owner");
        d.undo();
        check(!d.has_floating_selection() && d.data.layers[0].specific == graph &&
                  d.data.layers[0].planes[0].specific == child &&
                  d.data.layers[0].common.name == ascii("current owner"),
              "scoped vector Undo restores owner and child storage while retaining common properties");
        d.redo();
        check(d.has_floating_selection() && d.data.layers[0].specific == cut,
              "scoped vector Redo restores source storage and Float independently");
    }
}
Document* allocation_document{};
const Document* allocation_selection{};
bool allocation_called{};
void inner_selection() {
    allocation_called = true;
    allocation_document->select_region(cleared_selection(), "newer selection");
}
void inner_adoption() {
    allocation_called = true;
    allocation_document->adopt_current_selection(*allocation_selection);
}
Document allocation_source() {
    Document d(marked(32, 6, false, false));
    d.application_vector_selection_flags = 0x101;
    d.set_region_selection(full_selection(16, 16));
    return d;
}
void document_allocation_boundaries() {
    const auto base = allocation_source();
    auto counted = base;
    capture_allocation::count = 0;
    capture_allocation::counting = true;
    counted.begin_floating_selection_move("allocation capture");
    capture_allocation::counting = false;
    const auto allocations = capture_allocation::count;
    check(allocations > 4, "count complete staged Paint capture allocations");
    const auto wire = encode_cel(base.data);
    for (auto at : {std::size_t{0}, allocations / 2, allocations - 1}) {
        auto d = base;
        capture_allocation::fail = long(at);
        bool failed{};
        try {
            d.begin_floating_selection_move("allocation capture");
        } catch (const std::bad_alloc&) {
            failed = true;
        }
        capture_allocation::fail = -1;
        check(failed && !d.can_undo() && !d.has_floating_selection() && encode_cel(d.data) == wire,
              "early, transfer and final capture allocation failures leave source and history unpublished");
    }
    {
        auto d = base;
        allocation_document = &d;
        allocation_called = false;
        capture_allocation::after = allocations - 1;
        capture_allocation::hook = inner_selection;
        bool failed{};
        try {
            d.begin_floating_selection_move("allocation capture");
        } catch (const std::exception&) {
            failed = true;
        }
        capture_allocation::hook = nullptr;
        check(allocation_called && failed && !d.has_floating_selection() && !d.region_selection.active() &&
                  d.can_undo(),
              "late Begin allocation reentry preserves newer selection history and rejects the outer capture");
    }
    auto replay_base = counted;
    replay_base.undo();
    replay_base.transact("ordinary source history", [](DocumentData& data) {
        auto a = decode_vector_paint_archive(data.layers[0]);
        a.base.lines[0].value.color = 123;
        data.layers[0].specific = encode_vector_paint_archive(a);
    });
    counted = replay_base;
    capture_allocation::count = 0;
    capture_allocation::counting = true;
    counted.undo();
    capture_allocation::counting = false;
    const auto replay_allocations = capture_allocation::count;
    for (auto at : {std::size_t{0}, replay_allocations / 2, replay_allocations - 1}) {
        auto d = replay_base;
        allocation_document = &d;
        allocation_called = false;
        capture_allocation::after = at;
        capture_allocation::hook = inner_selection;
        bool failed{};
        try {
            d.undo();
        } catch (const std::exception&) {
            failed = true;
        }
        capture_allocation::hook = nullptr;
        check(
            allocation_called && failed && !d.region_selection.active() &&
                decode_vector_paint_archive(d.data.layers[0]).base.lines[0].value.color == 123,
            "generic history stabilization and replay preserve nested selection without borrowing live stack storage");
    }
    auto publication = replay_base;
    auto prepared = publication.data;
    ++prepared.layers[0].common.field_14;
    counted = publication;
    auto measured = prepared;
    capture_allocation::count = 0;
    capture_allocation::counting = true;
    counted.publish_prepared_without_history(std::move(measured), counted.state_generation());
    capture_allocation::counting = false;
    const auto publish_allocations = capture_allocation::count;
    auto adoption = publication;
    adoption.data.layers[0].current_plane = 1;
    adoption.data.layers[0].planes[0].common.flags[1] = 0;
    adoption.data.layers[0].planes[0].common.flags[2] = 0;
    adoption.data.layers[0].planes[1].common.flags[2] = 1;
    allocation_document = &publication;
    allocation_selection = &adoption;
    allocation_called = false;
    capture_allocation::after = publish_allocations - 1;
    capture_allocation::hook = inner_adoption;
    publication.publish_prepared_without_history(std::move(prepared), publication.state_generation());
    capture_allocation::hook = nullptr;
    check(
        allocation_called && publication.data.layers[0].current_plane == 1 &&
            !publication.data.layers[0].planes[0].common.flags[1] &&
            publication.data.layers[0].planes[1].common.flags[2],
        "baseline allocation during storage publication preserves generation-free current selection and visibility adoption");
}
}  // namespace
int main() {
    try {
        empty_bindings();
        converter_damage();
        empty_plane_map();
        face_and_line_damage();
        pure_routes();
        pure_mask();
        owner_order();
        document_route();
        document_capture_history();
        document_baseline_lifecycle();
        document_mixed_dpi_history();
        ensure_only_source();
        duplicate_source_identities();
        scoped_source_history();
        document_allocation_boundaries();
        std::cout << checks << " floating Paint capture contracts passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
