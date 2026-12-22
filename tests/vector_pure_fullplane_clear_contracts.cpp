#include "vector_pure_fullplane_clear_fixture.hpp"
#include "../src/vector/edit/vector_pure_fullplane_clear.hpp"
#include "../src/vector/vector_tool_output_admission.hpp"
#include "retas/vector_color_metadata.hpp"
#include <cstdlib>
#include <iostream>
#include <new>

namespace fault {
std::size_t at{}, count{};
bool fail{};
std::stop_source* stop{};
void* allocate(std::size_t bytes) {
    if (at && ++count == at) {
        if (stop)
            stop->request_stop();
        if (fail)
            throw std::bad_alloc();
    }
    if (auto* p = std::malloc(bytes ? bytes : 1))
        return p;
    throw std::bad_alloc();
}
}  // namespace fault
void* operator new(std::size_t n) {
    return fault::allocate(n);
}
void* operator new[](std::size_t n) {
    return fault::allocate(n);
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
using namespace pure_fullplane_fixture;
std::size_t checks{}, literal_cases{}, fault_cases{};
std::string current_case;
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
    for (const auto& s : a.base.subcurves)
        b.refs += s.value.scales.size();
    for (const auto& m : a.base.models)
        b.refs += m.value.subcurves.size() + std::ranges::count_if(m.value.crosspoints, [](int id) { return id >= 0; });
    for (const auto& l : a.base.lines)
        b.refs += l.value.members.size();
    for (const auto& l : a.loops)
        b.refs += l.value.members.size();
    for (const auto& r : a.regions)
        b.refs += r.value.outer.members.size() + r.value.holes.size() + r.value.faces.size();
    for (const auto& p : l.planes) {
        if (p.family == 0x21110001 || p.family == 0x21120001)
            b.refs += vector_line_plane_references(p).size();
        else {
            vector_material_detail::PaintLists lists(p);
            for (const auto& ids : lists.ids)
                b.refs += ids.size();
        }
    }
    return b;
}
vector_clear_detail::ClearResult run(VectorPaintArchive& a, Layer& l, const std::vector<std::size_t>& selected,
                                     Ledger& b, std::stop_token stop = {}) {
    return vector_clear_detail::clear_pure_fullplane(a, l, selected, b.wire, b.nodes, b.refs, b.storage, b.work, stop);
}
std::vector<std::size_t> targets(Case c, bool multiple) {
    if (c == Case::FullNoSelected || c == Case::FullPendingOnly)
        return {};
    return multiple ? std::vector<std::size_t>{0, 1, 2, 3, 4} : std::vector<std::size_t>{0, 1, 2, 3};
}
void pixels(const DocumentData& d) {
    const auto wanted = want_rgba();
    for (int depth : {32, 64}) {
        const auto image = d.composite(depth);
        for (int y = 0; y < 16; ++y)
            for (int x = 0; x < 16; ++x)
                check(image.pixel(x, y) == wanted[std::size_t(y) * 16 + x], "complete independent RGBA32/64");
    }
}
void thumbnails(const DocumentData& d) {
    Reader r(d.preview);
    for (auto entry : std::array<std::array<int, 2>, 3>{{{1, 96}, {2, 48}, {4, 120}}}) {
        check(r.u16() == entry[0], "independent thumbnail tag");
        const auto image = decode_offscreen(r);
        const auto wanted = want_thumbnail_rgba(entry[1]);
        check(image.width == entry[1] && image.height == entry[1] && image.depth == 32 && image.resolution == 144,
              "independent thumbnail metadata");
        for (int y = 0; y < entry[1]; ++y)
            for (int x = 0; x < entry[1]; ++x)
                check(image.pixel(x, y) == wanted[std::size_t(y) * entry[1] + x],
                      "complete independent thumbnail pixels");
    }
    check(r.rest().empty(), "complete thumbnail payload");
}
void literal(int depth, unsigned alias, Case c, bool multiple, bool sparse, bool warm, int marked_face = 0,
             bool repeated_side = false, bool retained_width = false, bool repeated_member = false) {
    current_case = std::to_string(depth) + "/" + std::to_string(alias) + "/case" + std::to_string(int(c)) +
                   "/multiple" + std::to_string(multiple) + "/sparse" + std::to_string(sparse) + "/warm" +
                   std::to_string(warm) + "/face" + std::to_string(marked_face);
    const int hint = warm ? (sparse ? 90 : 8) : -2;
    const auto bytes =
        source(depth, alias, c, multiple, sparse, hint, marked_face, repeated_side, retained_width, repeated_member);
    auto d = decode_cel(bytes);
    auto expected = decode_cel(
        want(depth, alias, c, multiple, sparse, hint, marked_face, repeated_side, retained_width, repeated_member));
    auto& l = d.layers[0];
    // The expected file is loaded, while the edit retains its live allocator cursor.
    expected.layers[0].runtime_vector_high_water = want_runtime_h(c, multiple, sparse, hint);
    check(encode_cel(d, SavePolicy::ExactRaw, true) == bytes, "whole source ExactRaw literal");
    vector_tool_output_detail::admit_metadata(l);
    auto a = decode_vector_paint_archive(l);
    auto b = ledger(l, a);
    if (warm)
        l.runtime_vector_high_water[5] = hint;
    // The command never substitutes active plane for the explicit selected list.
    l.current_plane = 1;
    expected.layers[0].current_plane = 1;
    const auto out = run(a, l, targets(c, multiple), b);
    const auto wanted = result(c, multiple);
    check(out.performed == wanted.performed && out.erased_lines == wanted.erased_lines, "native BOOL and LC count");
    check(out.changed == wanted.changed && out.context == wanted.context, "independent source/context damage");
    check(l.current_plane == 1, "explicit child iteration preserves active Paint plane");
    std::array<int, 12> h{};
    std::copy(a.base.high_water.begin(), a.base.high_water.end(), h.begin());
    std::copy(a.face_high_water.begin(), a.face_high_water.end(), h.begin() + 6);
    auto wanted_h = wire_h(c, true, multiple, sparse, hint);
    if (retained_width) {
        wanted_h[1] = 3;
        wanted_h[4] = 1;
    }
    check(h == wanted_h, "all12 independent archive H lanes");
    check(l.runtime_vector_high_water == want_runtime_h(c, multiple, sparse, hint),
          "all12 independent runtime H lanes");
    check(b.nodes == ledger(expected.layers[0], decode_vector_paint_archive(expected.layers[0])).nodes,
          "live node accounting equals complete expected graph");
    if (c == Case::FullSoft)
        check(b.refs == ledger(expected.layers[0], decode_vector_paint_archive(expected.layers[0])).refs,
              "soft release live reference accounting equals independent expected graph");
    l.specific = encode_vector_paint_archive(a);
    const auto saved = encode_cel(d);
    check(saved == encode_cel(expected), "whole CEL matches independently authored wanted bytes");
    const auto reopened = decode_cel(saved);
    auto loaded_expected = expected;
    loaded_expected.layers[0].runtime_vector_high_water = {};
    check(encode_cel(reopened) == encode_cel(loaded_expected),
          "reopen reconstructs occupied pool H from independent expected records");
    check(encode_cel(reopened, SavePolicy::ExactRaw, true) == saved,
          "reopen retains exact live-save bytes independently of loaded H");
    check(encode_cel(decode_cel(encode_cel(reopened))) == encode_cel(reopened), "second canonical reopen is stable");
    // Fresh output consumer preparation is separate from expected construction.
    auto output = decode_vector_paint_archive(l);
    std::uint64_t storage{}, work{};
    if (repeated_side) {
        // Native/codec fresh nodes permit this repeated side pair; the current
        // normal Paint contour consumer does not admit it. Preserve private
        // wire semantics while explicitly rejecting public publication.
        check(d.has_unrendered_content() && reopened.has_unrendered_content(),
              "duplicate side contour remains outside normal output profile");
        bool rejected{};
        try {
            vector_tool_output_detail::admit_output(l, &output, storage, work);
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "actual duplicate-side output consumer rejects publication");
    } else {
        check(!d.has_unrendered_content() && !reopened.has_unrendered_content(),
              "normal persistent consumer supports result");
        pixels(d);
        pixels(reopened);
        thumbnails(reopened);
        vector_tool_output_detail::admit_output(l, &output, storage, work);
    }
    ++literal_cases;
}
void literals() {
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (auto c : cases)
                for (bool multiple : {false, true})
                    for (bool sparse : {false, true})
                        for (bool warm : {false, true})
                            literal(depth, alias, c, multiple, sparse, warm);
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (int face : {1, 2})
                literal(depth, alias, Case::FullPendingOnly, false, false, false, face);
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            literal(depth, alias, Case::FullSoft, true, true, true, 0, true);
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            literal(depth, alias, Case::FullSoft, true, true, true, 0, false, true);
    for (int depth : {32, 64})
        for (unsigned alias : {0x21110001u, 0x21120001u})
            for (bool multiple : {false, true})
                literal(depth, alias, Case::FullSoft, multiple, true, true, 0, false, false, true);
}
// Capture every field this leaf can write before its materializer; malformed
// typed archives intentionally cannot pass the production encoder.
Bytes phase_state(const VectorPaintArchive& a, const Layer& l) {
    Writer w;
    for (auto h : a.base.high_water)
        w.i32(h);
    for (auto h : a.face_high_water)
        w.i32(h);
    for (const auto& m : a.base.models) {
        w.i32(m.index);
        w.u32(m.value.flags);
        w.i32(m.value.line);
        for (auto n : m.value.targets)
            w.i32(n);
        for (auto n : m.value.target_kinds)
            w.i32(n);
    }
    for (const auto& line : a.base.lines) {
        w.i32(line.index);
        w.i32(int(line.value.members.size()));
        for (auto m : line.value.members) {
            w.i32(m.model);
            w.i32(m.selector);
        }
        w.raw(line.suffix);
    }
    for (const auto& p : l.planes) {
        w.i32(p.common.flags[3]);
        w.section(p.specific);
    }
    for (auto hint : l.runtime_vector_high_water) {
        w.i32(hint ? 1 : 0);
        w.i32(hint.value_or(0));
    }
    return w.data;
}
void rejects() {
    for (int kind = 0; kind < 17; ++kind) {
        auto d = decode_cel(source(64, 0x21120001, Case::FullSoft, true));
        auto& l = d.layers[0];
        auto a = decode_vector_paint_archive(l);
        auto b = ledger(l, a);
        auto selected = targets(Case::FullSoft, true);
        std::stop_source stop;
        if (kind == 0)
            stop.request_stop();
        if (kind == 1)
            b.work = vector_material_detail::max_work;
        if (kind == 2)
            b.storage = vector_material_detail::max_bytes;
        if (kind == 3)
            b.wire = std::uint64_t(UINT32_MAX) + 1;
        if (kind == 4)
            b.nodes = 0;
        if (kind == 5)
            b.refs = UINT64_MAX;
        if (kind == 6)
            selected.push_back(999);
        if (kind == 7)
            selected.push_back(0);
        if (kind == 8)
            l.planes[4].common.resolution = 144;
        if (kind == 9)
            a.base.models.back().value.line = 0;
        if (kind == 10)
            a.base.models.back().value.targets[1] = -1;
        if (kind == 11)
            a.base.lines.back().value.members.push_back(a.base.lines.front().value.members[0]);
        if (kind == 12)
            l.planes[4].specific = l.planes[0].specific;
        if (kind == 13)
            a.faces[0].value.region = 1;
        if (kind == 14)
            a.border.regions.push_back(0);
        if (kind == 15)
            l.runtime_vector_high_water[5] = 0;
        if (kind == 16)
            b.refs = 0;
        const auto before = phase_state(a, l);
        bool rejected{};
        try {
            (void)run(a, l, selected, b, stop.get_token());
        } catch (const std::exception&) {
            rejected = true;
        }
        check(rejected, "cancel/resource/late invalid/ownership/cursor rejection");
        check(phase_state(a, l) == before, "complete preflight precedes mark/LC/cursor writes");
    }
}
void cross_page() {
    auto d = decode_cel(source(64, 0x21120001, Case::FullSoft, true));
    auto& l = d.layers[0];
    auto a = decode_vector_paint_archive(l);
    a.regions[0].value.holes.clear();
    a.loops[1].value.region = 32;
    a.regions.push_back({32, {{{}, 32, {}, {}}, {1}, {}}, {}});
    a.border.regions.push_back(32);
    a.face_high_water[1] = 32;
    a.faces[0].value.flags |= 0x10000;
    auto b = ledger(l, a);
    const auto out = run(a, l, targets(Case::FullSoft, true), b);
    check(out.performed && out.erased_lines == 2 && a.base.lines.empty(),
          "canonical Clear pending spans pages without losing either Line release");
    l.specific = encode_vector_paint_archive(a);
    check(decode_vector_paint_archive(l).regions.size() == 3,
          "cross-page pending keeps complete retained flagged geometry and Region closure");
}
void fault_sweep() {
    for (auto c : {Case::FullSoft, Case::FullPendingOnly}) {
        auto source_data = decode_cel(source(32, 0x21110001, c));
        const auto original = encode_cel(source_data);
        const auto selected = targets(c, false);
        auto successful = source_data;
        auto graph = decode_vector_paint_archive(successful.layers[0]);
        auto b = ledger(successful.layers[0], graph);
        fault::at = std::numeric_limits<std::size_t>::max();
        fault::count = 0;
        (void)run(graph, successful.layers[0], selected, b);
        const auto allocations = fault::count;
        fault::at = 0;
        check(allocations > 0 && allocations < 2000, "bounded complete leaf allocation sweep");
        for (bool fail : {false, true})
            for (std::size_t at = 1; at <= allocations; ++at) {
                auto candidate = source_data;
                auto a = decode_vector_paint_archive(candidate.layers[0]);
                auto budget = ledger(candidate.layers[0], a);
                std::stop_source stop;
                fault::count = 0;
                fault::at = at;
                fault::fail = fail;
                fault::stop = fail ? nullptr : &stop;
                bool rejected{};
                try {
                    (void)run(a, candidate.layers[0], selected, budget, stop.get_token());
                } catch (const std::exception&) {
                    rejected = true;
                }
                fault::at = 0;
                fault::fail = false;
                fault::stop = nullptr;
                check(rejected, "every allocation stop/bad_alloc rejects private candidate");
                check(encode_cel(source_data) == original, "discarded candidate preserves complete live source");
                ++fault_cases;
            }
    }
}
}  // namespace
int main() {
    try {
        literals();
        rejects();
        cross_page();
        fault_sweep();
        std::cout << "PASS " << checks << " checks; " << literal_cases << " complete independent FullPlane cases; "
                  << fault_cases << " allocation cancel/failure cases\n";
    } catch (const std::exception& e) {
        fault::at = 0;
        std::cerr << "FAIL " << current_case << " after " << checks << " checks: " << e.what() << '\n';
        return 1;
    }
}
